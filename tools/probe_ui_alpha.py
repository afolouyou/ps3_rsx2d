#!/usr/bin/env python3
"""Host-side validation of the UI-atlas alpha cutout (RSX2D_PROBE build).

Why this exists instead of asserts in the guest: under RPCS3, GPU writes are not
mirrored into guest-visible memory, so a `fb.ptr` readback returns zeros and any
guest-side alpha assert fails on a *correct* render. The only honest check under
emulation is to sample the real window. This script drives the probe build
(`-DRSX2D_PROBE`, which holds a known UI-alpha pattern on screen) and asserts:

  * the opaque half of the UI quad composited to ~50% of its tint (the command
    alpha reached the blend constant), and
  * the alpha-0 half stayed pure black (the shader `discard` removed it).

Either failing is a real regression: a dead discard paints the alpha-0 side (the
V3a white-box bug), a dead blend constant pins the drawn side to 0x00 or full
tint. Exits non-zero on failure so it can gate a commit.

Usage: probe_ui_alpha.py [--keep] [--display :1] <path-to-probe.self>

The probe build must already exist; see the module AGENTS.md for the
`-DRSX2D_PROBE` build recipe.
"""

import os
import re
import subprocess
import sys
import time

from PIL import Image

PROBE_W = 512
PROBE_H = 128
# The probe draws the tint 0x80ff0000 (50% red) over a *black* band, so a
# working constant-alpha blend lands at round(0.5 * 255) = 128. The two
# neighbouring failure modes are far outside this window, which is the point:
#   - src-alpha (the V3a bug) ignores the command alpha and paints 255;
#   - a dead blend constant either hides the quad (0) or pins it to the tint.
EXPECT_DRAWN_RED = (112, 144)
EXPECT_CUT_MAX = 12  # max channel value tolerated on the discarded half


def die(msg):
    print(f"FAIL: {msg}", file=sys.stderr)
    sys.exit(1)


def build_probe_band(img_w, img_h):
    """Return (x0, y0, x1, y1) of the probe band inside a window of img size.

    The guest centres the band on its own 1280x720 framebuffer; RPCS3 scales that
    into the window, so we scale the same rectangle here rather than trusting
    window pixels to be 1:1.
    """
    guest_w, guest_h = 1280, 720
    sx, sy = img_w / guest_w, img_h / guest_h
    x0 = ((guest_w - PROBE_W) // 2) * sx
    y0 = ((guest_h - PROBE_H) // 2) * sy
    return (int(x0), int(y0), int(x0 + PROBE_W * sx), int(y0 + PROBE_H * sy))


def sample(px, box, size):
    """Peak channel value in a box (we want the brightest texel, not an avg)."""
    w, h = size
    x0, y0, x1, y1 = box
    peak = 0
    for y in range(max(0, y0), min(y1, h)):
        for x in range(max(0, x0), min(x1, w)):
            r, g, b = px[x, y][:3]
            peak = max(peak, r, g, b)
    return peak


def sample_red(px, box, size):
    w, h = size
    x0, y0, x1, y1 = box
    peak = 0
    for y in range(max(0, y0), min(y1, h)):
        for x in range(max(0, x0), min(x1, w)):
            peak = max(peak, px[x, y][0])
    return peak


TTY_LOG = os.environ.get(
    "XDG_CACHE_HOME", os.path.expanduser("~/.cache")) + "/rpcs3/TTY.log"
TTY_MARKER = "probe pattern held"


def wait_for_pattern(deadline):
    """Block until the guest says it is holding the pattern.

    Sleeping a fixed time is wrong here: the RPCS3 window appears seconds before
    the guest has booted, so an early grab catches a black frame and reports a
    false failure. The guest's own marker is the only reliable sync point.
    """
    while time.time() < deadline:
        try:
            with open(TTY_LOG, "r", errors="replace") as fh:
                if TTY_MARKER in fh.read():
                    return True
        except OSError:
            pass
        time.sleep(0.5)
    return False


def launch_and_grab(self_path, display):
    env = dict(os.environ, DISPLAY=display, QT_QPA_PLATFORM="xcb")
    log = open("/tmp/opencode/probe_rpcs3.log", "wb")
    proc = subprocess.Popen(
        ["rpcs3", "--allow-any-location", "--no-gui", self_path],
        env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True,
    )
    try:
        import subprocess as sp

        if not wait_for_pattern(time.time() + 90):
            die(f"guest never reported '{TTY_MARKER}' (see /tmp/opencode/probe_rpcs3.log)")

        wid = None
        deadline = time.time() + 40
        while time.time() < deadline:
            r = sp.run(["xdotool", "search", "--onlyvisible", "--name", "rsx2d"],
                       capture_output=True, text=True)
            if r.returncode == 0 and r.stdout.strip():
                wid = r.stdout.strip().splitlines()[0]
                break
            time.sleep(1)
        if not wid:
            die("no RPCS3 window appeared (is DISPLAY set and the probe built?)")
        time.sleep(1)
        out = "/tmp/opencode/probe_shot.png"
        sp.run(["import", "-window", wid, out], check=True)
        return out
    finally:
        # Clean up RPCS3. It installs as an AppImage-style wrapper, so the
        # process we spawned is a launcher whose real child is
        # "AppRun.wrapped" -- killing only the parent leaves the window up and
        # proc.wait() blocks forever. The pgrep pattern also matches this
        # script's own command line, so skip our own pid, exactly as the
        # module AGENTS.md recipe does.
        import subprocess as sp

        for pat in ("rpcs3", "AppRun.wrapped"):
            for pid in sp.run(["pgrep", "-f", pat], capture_output=True,
                              text=True).stdout.split():
                if pid not in (str(os.getpid()), str(proc.pid)):
                    try:
                        os.kill(int(pid), 15)
                    except (ProcessLookupError, ValueError, PermissionError):
                        pass
        log.close()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def main():
    if "--keep" in sys.argv:
        sys.argv.remove("--keep")
    display = os.environ.get("DISPLAY", ":1")
    if "--display" in sys.argv:
        i = sys.argv.index("--display")
        display = sys.argv[i + 1]
        del sys.argv[i : i + 2]
    if len(sys.argv) != 2:
        die(__doc__)

    self_path = sys.argv[1]
    if not os.path.exists(self_path):
        die(f"{self_path} does not exist (build with -DRSX2D_PROBE first)")

    shot = launch_and_grab(self_path, display)
    im = Image.open(shot).convert("RGB")
    px = im.load()
    x0, y0, x1, y1 = build_probe_band(im.width, im.height)
    # The atlas cuts at u=0.5, mid-band. Sample a quarter into each half, well
    # clear of the cut line and the band edges.
    mx = (x1 - x0)
    drawn = sample_red(px, (x0 + mx // 8, y0 + (y1 - y0) // 2,
                            x0 + mx * 3 // 8, y0 + (y1 - y0) // 2 + 2), im.size)
    cut = sample(px, (x0 + mx * 5 // 8, y0 + (y1 - y0) // 2,
                      x0 + mx * 7 // 8, y0 + (y1 - y0) // 2 + 2), im.size)

    lo, hi = EXPECT_DRAWN_RED
    print(f"probe: drawn-half red={drawn} (expect {lo}..{hi}), "
          f"cut-half peak={cut} (expect <={EXPECT_CUT_MAX})")

    if not (lo <= drawn <= hi):
        if drawn >= 250:
            die("drawn half is at full tint -> command alpha ignored (src-alpha?)")
        if drawn <= EXPECT_CUT_MAX:
            die("drawn half is black -> the UI quad is invisible (blend wrong?)")
        die(f"drawn half red={drawn} outside {lo}..{hi}")
    if cut > EXPECT_CUT_MAX:
        die(f"alpha-0 half has content (peak={cut}) -> shader discard is dead "
            "(this is the V3a white-box bug)")
    print("PASS: ui cutout + constant alpha verified from the window")


if __name__ == "__main__":
    main()
