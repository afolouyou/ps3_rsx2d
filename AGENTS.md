# rsx2d — PS3 RSX 2D Rendering Library (C + Nim)

Baseline: builds, boots in RPCS3 at 60 FPS, framebuffer verified (see *Verify*).
Target: a PS4-style left-side Quick Menu layered on top of this renderer.

## Build

The toolchain file is **mandatory**. Without it CMake silently picks the *host*
gcc and the build dies inside PSL1GHT headers with a misleading
`invalid pointer mode 'SI'` (host pointers are 64-bit, `__mode__(SI)` is not).

```sh
. ./env.sh                                  # exports PS3DEV + PATH
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ps3-rsx2d-toolchain.cmake
cmake --build build                         # rsx2d lib + rsx2d_sample + .self
cmake --build build --target rsx2d_sample_pkg
cmake --build build --target install-local  # lib+header into $PS3DEV/ppu
```

- `PS3DEV=/opt/ps3dev` (ps3dev nightly prebuilt: PPU GCC 13.2.0, spu-gcc 9.5.0;
  PSL1GHT built from source into the same prefix). Auto-detected by `env.sh`,
  `CMakeLists.txt` and the toolchain file — you rarely need to set it.
- **Delete `build/` before reconfiguring.** A cached `CMakeCache.txt` pins the
  old toolchain path and the new flags are silently ignored.
- `cmake` needs `-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY` (already set in
  the toolchain file) because a cross build cannot link a runnable probe.
- `tools/ppu-gcc-wrapper.sh` is the compiler; it pins `PSL1GHT` because PSL1GHT's
  gcc specs read that env var at link time.

### Environment repairs already applied (do not undo)

- `sudo ln -sf /usr/lib/libjsoncpp.so.27 /usr/lib/libjsoncpp.so.26` — the system
  `cmake` is linked against jsoncpp soname 26 while the system has 1.9.8 (27).
  If `cmake` dies with `libjsoncpp.so.26: cannot open shared object file`, that
  symlink is gone.
- `ps3-env` / `ps3-ppu-binutils` (AUR) were **removed** so pacman does not fight
  the tarball install. Do not reinstall them over `/opt/ps3dev`.

## Verify

No screenshot tool can be trusted by eye, and the guest's `fprintf(stderr, ...)`
never reaches `RPCS3.log`. Verify rendering by sampling the window's pixels and
comparing against the literal colors in the source:

```sh
QT_QPA_PLATFORM=xcb import -window <win> /tmp/f.png
convert /tmp/f.png -format %c -depth 8 histogram:info:- | sort -rn | head
```

A healthy frame shows the exact literals from `sample/main.c` — `#101824`
background (`main.c:131`), `#305f7a` / `#4a7a9c` bars, and the cyan/green
checkerboard (`#109AC4` / `#115704`) from `make_checker`.

### RPCS3 gotchas

- The positional argument is a **SELF**, not a `.pkg`. Passing the `.pkg` gives
  the useless `Booting ... failed! Reason: Invalid file or folder`.
- `--allow-any-location` is required (it is an AppImage-style install in
  `/opt/rpcs3`). `--no-gui` still creates a real Vulkan window.
- Proven launch recipe (repeatedly reliable):
  `setsid nohup env DISPLAY=:1 QT_QPA_PLATFORM=xcb rpcs3 --allow-any-location --no-gui build/sample/rsx2d_sample.self > /tmp/opencode/r.log 2>&1 < /dev/null & disown`
  then, in a *separate* tool call: `xdotool search --name 'rsx2d'` for the window
  id and `import -window <id> /tmp/opencode/f.png`. **Never** `pkill -f
  AppRun.wrapped` inside the launch command — the pattern matches the shell's
  own `-c` string and the shell kills itself, often taking the instance with it
  (the instance then dies within seconds). Clean up via
  `for p in $(pgrep -f AppRun.wrapped); do [ "$p" != "$$" ] && kill "$p"; done`.
- **Do not spawn RPCS3 through the PTY tool**: it receives a `closeEvent` ~13s
  in. Do not send `xdotool key` synthetic input — RPCS3 maps keys to close the
  window. Without `QT_QPA_PLATFORM=xcb` Qt picks Wayland: the process renders
  but the window has no name and `xdotool search` finds nothing.
- The guest's `fprintf(stderr, ...)` goes to
  `$XDG_CACHE_HOME/rpcs3/TTY.log`, not RPCS3.log, and RPCS3 drops the guest's
  **argv** (so `--flags` never reach the app; the sample's `--selftest` only
  works if `do_selftest = 1` is hardcoded in `main.c`).
- `sys_process_exit [1]` appears on every shutdown — it does **not** prove the
  guest exited on its own.
- Guest-PPU reads of the framebuffer (`fb.ptr`) return **zeros** in RPCS3 (GPU
  writes are not reflected in guest-visible memory): readback cannot validate
  rendering, only host-side window snapshots can.

## Architecture

- **Singleton, no opaque context.** `ps3_rsx2d_init(host_addr, host_size)` takes
  the app's own `memalign`'d region (sample uses 32 MiB); buffers and texture are
  carved from it. No `malloc` in the library.
- **Command list API.** The app fills `ps3_rsx2d_cmd[]` each frame and
  `ps3_rsx2d_draw()` splits it into **three** GPU passes: opaque fill quads
  (`FILL_RECT`, 7 floats/vertex, blend **off**), translucent quads
  (`BLEND_RECT`, color `0xAARRGGBB`, drawn in per-alpha runs via constant-color
  blending), then textured quads (`TEXTURED_QUAD`, 9 floats/vertex, half-float
  UVs in `PS3_RSX2D_UV_SCALE=1024` units, src-alpha blend, `A8R8G8B8` LINEAR).
  Pass order is fixed and independent of command order.
- **Blue-quad alpha is real, SRC_ALPHA is a trap on RPCS3.** The display-buffer
  surface in RPCS3 ignores the fragment alpha with `SRC_ALPHA` factors — output
  comes out fully opaque no matter the alpha (vertex color, shader constant, or
  texture texel all behave as alpha=1). `NV4097_SET_BLEND_COLOR` is packed
  `0xAARRGGBB` and **works** in RPCS3, so `BLEND_RECT` is emitted with
  `GCM_CONSTANT_ALPHA`/`GCM_ONE_MINUS_CONSTANT_ALPHA` keyed on the register
  alpha; each run of quads sharing an alpha byte is its own draw call. This is
  also valid GCM code for real hardware.
- **The UI layer is `ps3_rsx2d_ui.c` (header `ps3_rsx2d_ui.h`).** It produces
  commands only — no GPU state, no context. `ui_fill` / `ui_blend` push one
  quad (clamped to `max`, returning the new count); `ui_text[_width|_height]`
  render the baked monochrome bitmap font in `lib/src/ps3_rsx2d_font.h`
  (column-major `uint16_t` cells, bit N = row N, one quad per vertical run).
  Every text/label on screen — the sample's scene label and the Quick Menu's
  items — goes through this one path, so a font tweak touches one file.
- **One UI unit per 360px of frame height:** `ps3_rsx2d_ui_scale_for_height`
  returns 720p→2, 1080p→3 (clamped 1..4). Menus built in units (see
  `qm_metrics`) keep identical proportions across resolutions. Text scales by
  exact integers so it stays crisp; it always composites as `BLEND_RECT`,
  so its alpha byte is per-command and blends correctly everywhere.
- **Real caps:** `PS3_RSX2D_MAX_CMDS 8192`, `MAX_VERTS = 8192*4`,
  `MAX_TEX_QUADS 8192`. Framebuffers are **caller-owned with no library cap** —
  `ps3_rsx2d_add_framebuffer()` just `rsxMemalign`s and calls
  `gcmSetDisplayBuffer(id, ...)`, so the id must be a valid display buffer id.
- **PPU→RSX coherency** is `sync_range()`: `dcbst` every 32 bytes then
  `eieio; isync`, over vertex buffers before draws and over the texture before
  upload. Dropping it freezes textures under RPCS3.
- **Depth is Z16** at exactly `w*h*2` bytes with `pitch = w*2`.
- **`state.state != 0` in `ps3_rsx2d_init` is the correct PSL1GHT idiom** (the
  sample `cairo` does the same). Do not "fix" it.
- `lib/CMakeLists.txt` links only `gcm_sys rsx sysutil`; the sample adds
  `io rt lv2 m`. Keep the library's link surface minimal.

### Nim side

- Built with `--os:standalone --cpu:powerpc64 --mm:none --noMain:on
  --compileOnly:on`; only `@msample.nim.c` is generated and compiled by the PPU
  gcc. No Nim runtime ships in the ELF.
- Cross-boundary entrypoints are `{.exportc.}`: `rsx2d_nim_frame`,
  `rsx2d_nim_tag` (`nim/sample.nim`). `lib/include/ps3_rsx2d.h` is the single
  source of truth for both languages; `nim/ps3_rsx2d.nim` also mirrors the UI
  layer (`uiScaleForHeight`, `uiFill/Blend/Text`) for Nim-side consumers.
- `nim/panicoverride.nim` is mandatory — `system.nim` needs it under
  `--os:standalone`. Every Nim consumer must ship it.
- Generated C and the nimcache live in `build/sample/nimcache`; both are ignored.

### Shaders

Sources live in `shaders/` (`rect.vcg|fcg` for the two solid-color passes,
`tex.vcg|fcg` for the sprite pass) and are compiled by `tools/gen_shaders.py`
(`CGCOMP=/opt/ps3dev/bin/cgcomp tools/gen_shaders.py`), which emits the
`lib/src/{color,tex}_{vpo,fpo}.h` headers. cgcomp **takes the output path as a
positional argument** (`-v src.vcg out.vpo`, `-f src.fcg out.fpo`); `-o` exits 0
and silently writes nothing. `cgcomp -d <src> <out>` dumps the NV assembly to
`<out>.dump`. Cg conventions used here: inputs named `position` (float3:
POSITION), `color` (float4: COLOR0), `texcoord` (float2: TEXCOORD0), fragment
`uniform sampler2D texture`, output `oColor : COLOR0`, fp40/vp40 profiles.
After regenerating a header, update the `PS3_RSX2D_*_WORDS` macros in
`lib/src/ps3_rsx2d.c` to `((<py_bytes> + 3u) / 4u)` — sizes are 160/80/192/128
for rect_vp/rect_fp/tex_vp/tex_fp.

## Sample input

`read_pad()` in `sample/main.c` — **L1/R1** opens/closes the Quick Menu (which
**defaults to open at boot**), **UP/DOWN** moves the selected item and are passed
as *held* state so the menu's own auto-repeat (400ms delay / 90ms rate) scrolls
continuously; **CROSS** activates the selected item while the menu is open and
doubles as the sample's texture toggle only when the menu is closed; **CIRCLE /
TRIANGLE** close, **START** quits. All other buttons are edge-detected against a
`static prev_*` triple. `ioPadInit(7)` once, before the loop. The library never
touches input.

## Sample sysutil (XMB / PS button)

`sample/main.c` registers `sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0,
on_sysutil_event, NULL)` (socket `sysutil` is already in the toolchain; the
toolchain headers use the **PSL1GHT names** `SYSUTIL_MENU_OPEN/CLOSE`,
`SYSUTIL_DRAW_BEGIN/END`, `SYSUTIL_EXIT_GAME` — PS3DK uses the reference names
`CELL_SYSUTIL_*`, same values). Rules:

- **`sysUtilCheckCallback()` must run every frame**. The callback only flips
  `volatile` flags; it must never touch RSX, draw, or allocate (the XMB owns the
  system while events are delivered).
- Track both `SYSUTIL_MENU_OPEN/CLOSE` **and** `SYSUTIL_DRAW_BEGIN/END`
  (`xmb_active = menu_open || drawing`) — the overlay can be partially up before
  MENU_OPEN alone. While active, all local pad input is ignored.
- On open the Quick Menu is pinned open (its prior state saved as
  `menu_was_open`), on close it is restored — no bleeding between local and
  system menu.
- RPCS3 delivers these events when the **PS button is pressed** (gamepad
  binding); a keyboard key cannot be injected via `xdotool` (see Safety gates) —
  testing needs a connected controller. `EXIT_GAME` ends the loop and runs the
  normal teardown (including `sysUtilUnregisterCallback`).
- **Validated 2026-09-26**: Stadia controller mapped in RPCS3, PS button opens
  the XMB; the sample's label flips to `XMB open` while it is up and back to
  `XMB idle events=N` on close (N=42 in the reference run) — RPCS3 opens its own
  XMB overlay simultaneously; input gating + menu restore behaved as intended.

## Working order for the Quick Menu

Do not jump to the commercial-game overlay. Each tier must boot and be verified
first; the renderer work is reusable across all of them.

1. Quick Menu in-process on this sample (own `ps3_rsx2d` context, pad-driven).
2. Extend the library for real UI: alpha rect, a text backend, 720p/1080p scale.
3. `cellSysutil` `SYSTEM_MENU_OPEN/CLOSE` so the menu tracks the XMB. **Done in
   the sample** (`sysUtilRegisterCallback` + per-frame `sysUtilCheckCallback`).
4. Loadable Lv-2 `.prx`/`.sprx` module driven by a cooperating host.
5. VSH/XMB plugin — needs a different SDK; PSL1GHT has no VSH headers.
6. Commercial-game overlay — injection/hooks, and no library support exists here.

Reference for tier 3-4 lives outside this repo:
`/home/folou/.local/container/arch-build/sources/PS3DK`, sample
`samples/gcm/hello-ppu-cellgcm-sysmenu` (sysutil callback + `cellDbgFont` text).
PS3DK is a Windows-first successor to PSL1GHT that installs to
`$PS3DEV/ps3dk`; it has **no VSH headers and no `rsxInitFromContext`**, so it
does not unlock cross-process by itself.

## Safety gates

Keep hard bounds on command count, vertex count, texture size and framebuffer
count. Progression: build → RPCS3 boot → basic render/input → alpha/texture →
long stress runs → real hardware. Re-verify the histogram after every change to
the render path; a silently blank framebuffer is the common failure here.
