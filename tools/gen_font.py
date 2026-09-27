#!/usr/bin/env python3
"""Bake a monochrome ASCII bitmap font into a C table for rsx2d.

Each glyph is rasterized by FreeType on the build host (freetype-py), so the
cell grid, the shared baseline and the per-glyph spacing come from the font's
real metrics: bitmap_top gives the baseline directly (no canvas/gravity
tricks) and advance.x is the font's own typographic advance. Ink keeps its
left side bearing inside the cell, so caps, descenders, punctuation and
spaces are positioned exactly as the designer intended, with hinting.

Output is column-major -- one byte per column, bit N = row N -- the classic
embedded font layout, plus a per-glyph advance so a proportional sans stays
proportional instead of getting uniform mono spacing. The generator asserts
that no glyph overflows its cell and that the result is reproducible, so a
bad bake fails loudly here instead of producing subtly corrupt text on the PS3.

Runs on the build host, not the guest: the PS3 toolchain cannot rasterize
fonts, so the raster is baked once and committed. Re-run only when the font,
size, weight or charset changes:

    python3 tools/gen_font.py lib/src/ps3_rsx2d_font.h

Font and size are overridable so a style swap is one re-bake:

    RSX2D_FONT=/path/to/Sans.ttf RSX2D_POINTSIZE=16 \
        python3 tools/gen_font.py lib/src/ps3_rsx2d_font.h

--check re-bakes and diffs against the committed header, so a stale bake
fails in verification instead of silently regressing:

    python3 tools/gen_font.py --check lib/src/ps3_rsx2d_font.h

Requires the host-side binding (never a guest dependency):

    python3 -m pip install freetype-py
"""
import hashlib
import os
import sys

try:
    import freetype
except ImportError:
    freetype = None

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.environ.get("RSX2D_FONT",
                      os.path.join(HERE, "fonts", "LiberationSans-Regular.ttf"))
POINTSIZE = int(os.environ.get("RSX2D_POINTSIZE", "14"))
FIRST, LAST = 0x20, 0x7E

# Pinned so a bare re-bake reproduces the committed header byte-for-byte.
FONT_SHA256 = "76d04c18ea243f426b7de1f3ad208e927008f961dc5945e5aad352d0dfde8ee8"

# >THRESHOLD counts as ink, matching ImageMagick's "-threshold 50%".
THRESHOLD = 127

CHARS = "".join(chr(c) for c in range(FIRST, LAST + 1))


def load_face():
    if freetype is None:
        sys.exit("freetype-py is required on the build host:\n"
                 "    python3 -m pip install freetype-py")
    with open(FONT, "rb") as fh:
        digest = hashlib.sha256(fh.read()).hexdigest()
    if digest != FONT_SHA256:
        sys.exit(
            f"{FONT}: SHA256 {digest} != pinned {FONT_SHA256}\n"
            "The vendored font changed; if that is deliberate, update FONT_SHA256.")
    face = freetype.Face(FONT)
    face.set_pixel_sizes(0, POINTSIZE)
    return face, freetype.version()


def raster_char(face, ch):
    """Rasterize glyph `ch`; return (left, top, w, rows, advance, bitrows).

    bitrows is a list of one integer per bitmap row (bit c = ink at column c)
    from FreeType's grayscale scanline; the glyph's cell offset and baseline
    are resolved later against the shared frame. Blank glyphs (space) return
    bitrows=None but keep their real advance.
    """
    face.load_char(ch, freetype.FT_LOAD_RENDER)
    slot = face.glyph
    bmp = slot.bitmap
    w, rows = bmp.width, bmp.rows
    adv = max(1, slot.advance.x >> 6)
    if w <= 0 or rows <= 0:
        return slot.bitmap_left, slot.bitmap_top, 0, 0, adv, None
    pitch = bmp.pitch if bmp.pitch > 0 else w
    buf = bmp.buffer
    bitrows = []
    for r in range(rows):
        row = 0
        for c in range(w):
            if buf[r * pitch + c] > THRESHOLD:
                row |= 1 << c
        bitrows.append(row)
    return slot.bitmap_left, slot.bitmap_top, w, rows, adv, bitrows


def bake(face):
    glyphs = [raster_char(face, ch) for ch in CHARS]

    blank = [i for i, g in enumerate(glyphs) if g[5] is None]
    if blank != [CHARS.index(" ")]:
        sys.exit(f"unexpected blank glyphs: {[CHARS[i] for i in blank]!r}")

    nonblank = [g for g in glyphs if g[5] is not None]
    ascent = max(g[1] for g in nonblank)          # bitmap_top of the tallest cap
    descent = max(g[3] - g[1] for g in nonblank)  # deepest descender below baseline
    min_left = min(g[0] for g in nonblank)
    shift = -min_left if min_left < 0 else 0      # tolerate left bearings < 0
    cell_w = max(shift + g[0] + g[2] for g in nonblank)
    cell_h = ascent + descent

    if cell_h > 16:
        sys.exit(f"cell height {cell_h} > 16: a column no longer fits one uint16_t")

    cells, advances = [], []
    for left, top, w, rows, adv, bitrows in glyphs:
        col = [0] * cell_w
        if bitrows is not None:
            c0 = shift + left
            for r in range(rows):
                cell_row = ascent - top + r          # ink bottom = baseline
                for c in range(w):
                    if bitrows[r] & (1 << c):
                        col[c0 + c] |= 1 << cell_row
        cells.append(col)
        advances.append(adv)
    return cell_w, cell_h, cells, advances


def render(cell_w, cell_h, glyphs, advances, ftype_ver):
    lines = [
        "/* Generated by tools/gen_font.py -- do not edit by hand.\n"
        " *\n"
        f" * {cell_w}x{cell_h} monochrome ASCII (0x{FIRST:02x}..0x{LAST:02x}), column-major:\n"
        f" * one uint16_t per column, bit N = row N. Per-glyph advances in\n"
        f" * rsx2d_font_adv come from the face (advance.x >> 6), so side bearings\n"
        f" * and proportions stay as the designer intended.\n"
        f" * 16-bit because a {cell_h}-row column does not fit in a byte.\n"
        f" * {os.path.basename(FONT)} @ {POINTSIZE}pt, FreeType "
        f"{ftype_ver[0]}.{ftype_ver[1]}.{ftype_ver[2]},\n"
        f" * SHA256 {FONT_SHA256[:16]}..\n"
        " */\n",
        "#ifndef PS3_RSX2D_FONT_H",
        "#define PS3_RSX2D_FONT_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define RSX2D_FONT_FIRST   0x{FIRST:02x}",
        f"#define RSX2D_FONT_LAST    0x{LAST:02x}",
        f"#define RSX2D_FONT_COUNT   {len(glyphs)}",
        f"#define RSX2D_FONT_CELL_W  {cell_w}",
        f"#define RSX2D_FONT_CELL_H  {cell_h}",
        f"#define RSX2D_FONT_LINE_H  {cell_h + 1}",
        "",
        f"static const uint16_t rsx2d_font[RSX2D_FONT_COUNT][RSX2D_FONT_CELL_W] = {{",
    ]
    for ch, cols in zip(CHARS, glyphs):
        label = ch.replace("\\", "\\\\").replace("'", "\\'")
        row = ", ".join(f"0x{v:04x}" for v in cols)
        lines.append(f"  {{{row}}}, /* {label} */")
    lines += ["};", "",
        f"static const uint8_t rsx2d_font_adv[RSX2D_FONT_COUNT] = {{"]
    for i, adv in enumerate(advances):
        label = CHARS[i].replace("\\", "\\\\").replace("'", "\\'")
        lines.append(f"  {adv:2d}, /* {label} */")
    lines += ["};", "",
              "#endif /* PS3_RSX2D_FONT_H */", ""]
    return "\n".join(lines)


def main():
    args = [a for a in sys.argv[1:] if a != "--check"]
    check = "--check" in sys.argv
    dst = args[0] if args else os.path.join("lib", "src", "ps3_rsx2d_font.h")
    face, ftype_ver = load_face()
    cell_w, cell_h, glyphs, advances = bake(face)
    text = render(cell_w, cell_h, glyphs, advances, ftype_ver)
    if check:
        with open(dst, "r", encoding="ascii") as fh:
            if fh.read() != text:
                sys.exit(f"--check FAILED: {dst} differs from a fresh FreeType "
                         "bake; re-run the generator (without --check)")
        print(f"--check OK: {dst} matches a fresh FreeType bake")
        return
    with open(dst, "w") as fh:
        fh.write(text)
    print(f"wrote {dst}: {len(glyphs)} glyphs, cell {cell_w}x{cell_h}, "
          f"advances {min(advances)}..{max(advances)}px")


main()