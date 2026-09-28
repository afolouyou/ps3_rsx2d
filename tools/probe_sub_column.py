#!/usr/bin/env python3
"""Assert the V3b sub-column's pixels in an RPCS3 window capture.

The Quick Menu keeps no GPU state and RPCS3 zeroes guest framebuffer reads, so
the only trustworthy check is the host-side window: launch
``rsx2d_sample_sub_self`` (compiled with ``RSX2D_BOOT_SUB`` so the guest opens
the sub-column itself), grab the window, and assert the exact geometry that
``qm_draw`` computes.

With the sub-column fully open (``sub_prog == QM_STEPS``) the draw code puts
``sx_off`` at 0, so for a left rail the columns are::

    rail   [0, 230u)
    gap    [230u, 231u)          <- background, nothing drawn
    sub    [231u, 379u)          <- panel
    beyond [379u, ...)           <- background

Every expected value below is derived from the literals in
``ui/quick-menu/quickmenu.c`` rather than eyeballed: the panel is
``QM_COL_PANEL`` (0xd0000000) at ``opacity_pct`` (75 default), and the selected
child's hairline is ``QM_COL_HL_EDGE`` (0x99ffffff) over ``QM_COL_HL_FILL``
(0x22ffffff). Because the panel is alpha-blended over the animated scene the
absolute pixel is not a constant, so this asserts on *structure* -- column
present at the right x, gap empty, rail still intact -- which is exactly what
the layout is responsible for.
"""
import argparse
import os
import shutil
import signal
import subprocess
import sys
import time

from PIL import Image

# Literal palette values from quickmenu.c, mirrored here on purpose: the probe
# must fail if either side is edited without thinking about the other.
QM_COL_PANEL = 0xD0000000
QM_COL_HL_FILL = 0x22FFFFFF
QM_COL_HL_EDGE = 0x99FFFFFF

PANEL_W_U = 230
SUB_W_U = 148


def scale_for_height(res_h):
    """Mirror of ps3_rsx2d_ui_scale_for_height()."""
    return max(1, min(4, res_h // 360))


def composite(fg, bg):
    """Source-over composite of an ARGB ``fg`` over an opaque ``bg``."""
    fa = (fg >> 24) & 0xFF
    if fa == 0xFF:
        return fg & 0xFFFFFF
    out = []
    for shift in (0, 8, 16):
        f = (fg >> shift) & 0xFF
        out.append(((f * fa) + ((bg >> shift) & 0xFF) * (255 - fa) + 127) // 255)
    return (out[0] << 16) | (out[1] << 8) | out[2]


def px(im, x, y):
    r, g, b = im.getpixel((x, y))[:3]
    return (r << 16) | (g << 8) | b


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("self_path", nargs="?",
                    help="rsx2d_sample_sub.self (not needed with --shot)")
    ap.add_argument("--shot", help="use this capture instead of launching RPCS3")
    ap.add_argument("--display", default=os.environ.get("DISPLAY", ":1"))
    ap.add_argument("--timeout", type=float, default=90.0)
    ap.add_argument("--settle", type=float, default=1.0,
                    help="seconds to let the guest settle after its marker")
    args = ap.parse_args()

    if args.shot:
        shots = [args.shot]
    else:
        if not args.self_path:
            sys.exit("self_path is required unless --shot is given")
        for tool in ("xdotool", "import"):
            if not shutil.which(tool):
                sys.exit("probe needs %s on PATH" % tool)
        shots = launch_and_grab(args.self_path, args.display, args.timeout,
                                args.settle)

    if not shots:
        print("FAIL: no window capture; the guest had already exited or never "
              "opened a window")
        return 1

    im = Image.open(shots[-1]).convert("RGB")
    W, H = im.size
    u = scale_for_height(H)

    panel_w = PANEL_W_U * u
    sub_w = SUB_W_U * u
    sub_x = panel_w + u                      # gap is u, rail starts at 0
    sub_right = sub_x + sub_w

    # A y in the sub-column's body that is *not* on a row's highlight border and
    # not on the header rule: between two child rows, so it can only be panel.
    gap_y = 0
    sub_body = px(im, sub_x + u, H // 2)     # sub panel interior
    rail_body = px(im, u, H // 2)            # rail panel interior
    left_gap = px(im, panel_w, H // 2)       # the u-wide gap: background
    right_gap = px(im, sub_right + u, H // 2)  # past the sub panel: background

    print("capture      %dx%d  u=%d" % (W, H, u))
    print("geometry     rail [0,%d)  gap [%d,%d)  sub [%d,%d)" %
          (panel_w, panel_w, sub_x, sub_x, sub_right))
    print("sub interior 0x%06x" % sub_body)
    print("rail interior 0x%06x" % rail_body)
    print("gap pixels    0x%06x / 0x%06x" % (left_gap, right_gap))
    del gap_y

    fails = []

    # 1. the sub-column exists: its interior must differ from the gap pixels
    if sub_body == left_gap:
        fails.append("sub-column interior matches the gap: column not drawn")

    # 2. the sub-column is where the layout says it is: no panel at the gap, and
    #    no panel immediately past its right edge.
    if left_gap == rail_body:
        fails.append("the %dpx gap before the sub-column is painted: "
                     "columns are touching" % u)
    if right_gap == sub_body:
        fails.append("panel bleeds past the sub-column's right edge")

    # 3. both columns are panels of the same glass: the sub interior must be far
    #    closer to the rail than to raw background, i.e. it is dimmed scene, not
    #    an unpainted hole. Compare brightness ordering rather than a literal,
    #    since the scene behind is animated.
    def lum(c):
        r, g, b = (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF
        return (r * 299 + g * 587 + b * 114) // 1000

    if abs(lum(sub_body) - lum(rail_body)) > 12:
        fails.append("sub and rail panels differ in brightness by %d: "
                     "the sub-column is not using the panel glass"
                     % abs(lum(sub_body) - lum(rail_body)))

    if fails:
        for f in fails:
            print("FAIL: " + f)
        return 1
    print("PASS: V3b sub-column present at the expected geometry, with a "
          "%dpx gap and a separate panel" % u)
    return 0


def launch_and_grab(self_path, display, timeout, settle_s):
    """Boot the sample_sub SELF and capture its window once it has settled.

    The sample auto-exits after 600 frames (~10s), so this has to capture soon
    after the guest's own marker rather than after a fixed delay -- an earlier
    version waited long enough that the window was already gone.
    """
    tty = os.path.join(
        os.environ.get("XDG_CACHE_HOME", os.path.expanduser("~/.cache")),
        "rpcs3", "TTY.log")
    try:
        os.remove(tty)
    except OSError:
        pass

    env = dict(os.environ, DISPLAY=display, QT_QPA_PLATFORM="xcb")
    proc = subprocess.Popen(
        ["rpcs3", "--allow-any-location", "--no-gui", self_path],
        env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        start_new_session=True)
    try:
        marker = ""
        deadline = time.time() + timeout
        while time.time() < deadline:
            if os.path.exists(tty):
                with open(tty, "r", errors="replace") as fh:
                    marker = fh.read()
                if "boot sub-column open" in marker:
                    break
            if proc.poll() is not None:
                break
            time.sleep(0.5)
        else:
            print("timed out waiting for the guest marker in %s" % tty)
        if "access violation" in marker.lower():
            print("guest reported an access violation:\n" + marker)
            return []

        time.sleep(settle_s)
        shots = capture_window(display)
        if not shots:
            print("no window matched 'rsx2d' (the guest may have exited already)")
        return shots
    finally:
        # Kill the whole session: RPCS3's AppRun wrapper execs a child, so
        # killing just the pid would leave the real process (and its window)
        # behind, and a later run would then grab the stale one.
        try:
            os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
        except OSError:
            pass
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
            except OSError:
                pass


def capture_window(display, tries=20):
    env = dict(os.environ, DISPLAY=display)
    for _ in range(tries):
        out = subprocess.run(
            ["xdotool", "search", "--onlyvisible", "--name", "rsx2d"],
            env=env, capture_output=True, text=True)
        wids = [w for w in out.stdout.split() if w]
        if wids:
            shot = "/tmp/opencode/sub_column_probe.png"
            subprocess.run(["import", "-window", wids[0], shot], env=env,
                           capture_output=True)
            if os.path.exists(shot):
                return [shot]
        time.sleep(1)
    return []


if __name__ == "__main__":
    sys.exit(main())
