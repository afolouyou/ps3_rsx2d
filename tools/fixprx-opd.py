#!/usr/bin/env python3
"""Compact the .opd section of a PS3 .prx produced by prx-gen.

The bare powerpc64-ps3-elf ld (binutils 2.22, linked with
--no-opd-optimize) leaves compiler-generated OPD entries in the full
PPC64 ELFv1 form: 24 bytes {code u64, toc u64, env u64}, described in
.rela.opd by one R_PPC64_ADDR64 plus one R_PPC64_TOC per block.

RPCS3 and the real PS3 loader, however, consume the 8-byte PPC32 form
{code u32, toc u32} described by two R_PPC64_ADDR32 relocations.  With
the 24-byte form the loader reads the code address from the high half of
the u64 (0x00000000) and jumps to 0x0.

This pass rewrites, in place, every 24-byte / ADDR64+TOC .opd block into
an 8-byte / ADDR32+ADDR32 descriptor and zeroes the now-dead padding.
All offsets and sizes stay the same, so the rest of the module is
untouched (and re-hashing / re-relocating already-relocated values is not
required; the loader re-bases them at load time just as before).

Usage: fixprx-opd.py <input.prx>
Writes the compacted module back into <input.prx>.
"""

import struct
import sys


def be8(d, o):
    return int.from_bytes(d[o:o + 8], "big")


def be4(d, o):
    return int.from_bytes(d[o:o + 4], "big")


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: fixprx-opd.py <input.prx>")

    path = sys.argv[1]
    data = bytearray(open(path, "rb").read())

    if data[0:4] != b"\x7fELF":
        sys.exit("not an ELF file: %s" % path)
    if data[5] != 2:
        sys.exit("not big-endian: %s" % path)
    elfclass = data[4]

    if elfclass == 2:  # ELFCLASS64
        (shoff,) = struct.unpack_from(">Q", data, 0x28)
        (shentsize, shnum, shstrndx) = struct.unpack_from(">HHH", data, 0x3A)
        read_word = be8
    elif elfclass == 1:  # ELFCLASS32
        (shoff,) = struct.unpack_from(">I", data, 0x20)
        (shentsize, shnum, shstrndx) = struct.unpack_from(">HHH", data, 0x2E)
        read_word = be4
    else:
        sys.exit("bad ELF class")

    get_sh = lambda i: (data, shoff + i * shentsize, elfclass, read_word)

    def sh_name_off(i):
        d, base, cls, r = get_sh(i)
        if cls == 2:
            return base + 0
        return base + 0

    def sh_fields(i):
        d, base, cls, r = get_sh(i)
        if cls == 2:
            name, ty, flags, addr, off, size = struct.unpack_from(
                ">IIQQQQ", d, base)
            link, entsize = struct.unpack_from(">IQ", d, base + 0x28)
        else:
            name, ty, flags, addr, off, size = struct.unpack_from(
                ">IIIIII", d, base)
            link, entsize = struct.unpack_from(">II", d, base + 0x24 + 4)
        return dict(name=name, type=ty, flags=flags, addr=addr, off=off,
                    size=size, link=link, entsize=entsize)

    # Section name strings
    sh = {i: sh_fields(i) for i in range(shnum)}
    strsh = sh[shstrndx]
    names = {}

    def cstr(o):
        e = data.index(b"\x00", o)
        return data[o:e].decode()

    for i, s in sh.items():
        names[i] = cstr(strsh["off"] + s["name"])

    def find_section(needle):
        for i, s in sh.items():
            if names[i] == needle:
                return i, s
        return None, None

    opd_id, opd = find_section(".opd")
    rela_id, rela = find_section(".rela.opd")
    if opd is None or rela is None:
        print("fixprx-opd: no .opd/.rela.opd in %s (nothing to compact)"
              % path)
        return

    R_ADDR32 = 1
    R_ADDR64 = 0x26
    R_TOC = 0x33
    relsz = 24 if elfclass == 2 else 12
    nrel = rela["size"] // relsz

    # Read relocations: (offset, info, addend) big endian.
    relocs = []
    for i in range(nrel):
        o = rela["off"] + i * relsz
        if elfclass == 2:
            roff, rinfo, radd = struct.unpack_from(">QQq", data, o)
            rtype = rinfo & 0xFFFFFFFF
            rsym = rinfo >> 32
        else:
            roff, rinfo = struct.unpack_from(">II", data, o)
            rtype = rinfo & 0xFF
            rsym = rinfo >> 8
            radd = 0
        relocs.append([roff, rsym, rtype, radd])

    # Index relocations by their offset within the .opd range.
    opd_start, opd_end = opd["addr"], opd["addr"] + opd["size"]
    by_off = {}
    for r in relocs:
        if opd_start <= r[0] < opd_end:
            by_off[r[0]] = r

    def opd_ptr(va):
        return opd["off"] + (va - opd["addr"])

    def patch_u32(va, val):
        struct.pack_into(">I", data, opd_ptr(va), val & 0xFFFFFFFF)

    def zero(va, n):
        data[opd_ptr(va):opd_ptr(va) + n] = b"\x00" * n

    # Find the symbol table linked from .rela.opd and the index of
    # __lv2_toc_base; a compacted ADDR32 toc relocation needs it (prx-gen
    # emits R_PPC64_TOC with symbol 0, which is meaningless as ADDR32).
    def sym_name(d, o):
        if elfclass == 2:
            name, info, other, shndx, value, size = struct.unpack_from(
                ">IBBHQQ", d, o)
        else:
            name, value, size, info, other, shndx = struct.unpack_from(
                ">IIIBBH", d, o)
        return name, value

    symtab = sh[rela["link"]]
    tocsym = None
    if elfclass == 2:
        entsiz = 24
    else:
        entsiz = 16

    def sym_name_at(i):
        nameoff, value = sym_name(data, symtab["off"] + i * entsiz)
        strsec = sh[symtab["link"]]
        if nameoff == 0:
            return ""
        o = data.index(b"\x00", strsec["off"] + nameoff)
        return data[strsec["off"] + nameoff:o].decode()

    for i in range(symtab["size"] // entsiz):
        if sym_name_at(i) in ("__lv2_toc_base", "ab"):
            tocsym = i
            break
    if tocsym is None:
        # Fallback: pre-prx-gen ELF lays out liblv2's dot-toc at 0x8218
        # (and prx-gen renames the symbol to "ab"). Use the absolute only
        # when no toc symbol was found by name.
        for i in range(symtab["size"] // entsiz):
            nameoff, value = sym_name(data, symtab["off"] + i * entsiz)
            if value == 0x8218:
                tocsym = i
                break
    if tocsym is None:
        sys.exit("__lv2_toc_base (0x8218) not found in symbol table")

    converted = 0
    used = set()
    for off in sorted(by_off):
        if off in used:
            continue
        e = by_off[off]
        nxt = by_off.get(off + 8)
        if e[2] == R_ADDR64 and nxt is not None and nxt[2] == R_TOC:
            # 24-byte PPC64 descriptor: {code u64 @b, toc u64 @b+8, env}
            code_va = off
            toc_va = off + 8
            code = be8(data, opd_ptr(code_va))
            toc = be8(data, opd_ptr(toc_va))
            if code >> 32:
                sys.exit("code > 32 bits at .opd %#x" % code_va)

            # Rewrite .rela.opd: ADDR32(code) @+0, ADDR32(toc) @+4.
            # The TOC relocation is emitted by prx-gen with symbol 0
            # (R_PPC64_TOC); a real ADDR32 needs __lv2_toc_base.
            e[0] = code_va
            e[2] = R_ADDR32
            e[3] = e[3]  # keep addend (relative to .text symbol)
            nxt[0] = off + 4
            nxt[1] = tocsym
            nxt[2] = R_ADDR32
            nxt[3] = 0

            # Rewrite .opd data: {u32 code, u32 toc}, pad with zeroes.
            patch_u32(code_va, code & 0xFFFFFFFF)
            patch_u32(off + 4, toc & 0xFFFFFFFF)
            zero(off + 8, 16)
            used.update((off, off + 8))
            converted += 1

    if not converted:
        # A module whose descriptors are already in fixed PPC32 inline
        # form (pure-assembler module_start/module_stop) has no .opd
        # blocks and nothing to compact: that is a pass, not an error.
        print("fixprx-opd: no .opd blocks in %s (nothing to compact)"
              % path)
        return

    # Flush relocations back to the file.
    for i, (roff, rsym, rtype, radd) in enumerate(relocs):
        o = rela["off"] + i * relsz
        if elfclass == 2:
            rinfo = (rsym << 32) | (rtype & 0xFFFFFFFF)
            struct.pack_into(">QQq", data, o, roff, rinfo, radd)
        else:
            rinfo = (rsym << 8) | (rtype & 0xFF)
            struct.pack_into(">II", data, o, roff, rinfo)

    open(path, "wb").write(data)
    print("fixprx-opd: compacted %d .opd block(s) in %s" % (converted, path))


if __name__ == "__main__":
    main()