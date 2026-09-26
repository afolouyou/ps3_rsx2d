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
- Config and logs live under `XDG_CONFIG_HOME` / `XDG_CACHE_HOME`
  (`.../arch-build/.config/rpcs3`, `.../arch-build/.cache/rpcs3/RPCS3.log`),
  **not** `~/.config/rpcs3`. The real emulator process is
  `/opt/rpcs3/AppRun.wrapped`, not `rpcs3` — `pgrep rpcs3` finds nothing.
- The window title carries the truth: `FPS: 60.01 | Vulkan | ...rsx2d_sample.self`.
- Synthetic X11 input (`xdotool key --window`) is unreliable and RPCS3 maps some
  keys to *close the window*. Don't trust pad input from automation; drive pad
  state from inside the guest instead.
- `cellSpurs ... ExceptionEventHandler` lines in the log are unresolved-import
  *notices*, not errors. Real trouble shows as `RSX: (Critical|Error)`.

## Architecture

- **Singleton, no opaque context.** `ps3_rsx2d_init(host_addr, host_size)` takes
  the app's own `memalign`'d region (sample uses 32 MiB); buffers and texture are
  carved from it. No `malloc` in the library.
- **Command list API.** The app fills `ps3_rsx2d_cmd[]` each frame and
  `ps3_rsx2d_draw()` splits it into two GPU passes: opaque fill quads (7
  floats/vertex, blend **off**), then textured quads (9 floats/vertex, half-float
  UVs in `PS3_RSX2D_UV_SCALE=1024` units, src-alpha blend, `A8R8G8B8` LINEAR).
  Colors are `0x00RRGGBB` — there is no alpha channel in `color`.
- **`FILL_RECT` cannot be translucent.** `ps3_rsx2d.c:493` sets
  `rsxSetBlendEnable(..., GCM_FALSE)`. A semi-transparent panel needs a new
  command kind or a textured quad; do not assume you can pass an alpha color.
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
  source of truth for both languages.
- `nim/panicoverride.nim` is mandatory — `system.nim` needs it under
  `--os:standalone`. Every Nim consumer must ship it.
- Generated C and the nimcache live in `build/sample/nimcache`; both are ignored.

### Shaders

`lib/src/ps3_rsx2d_{color,tex}_{vpo,fpo}.h` are **committed prebuilt cgcomp
blobs**; normal builds never invoke the compiler. `cgcomp` is on PATH but the
NVIDIA Cg Toolkit is not installed on Linux, so regenerating a `.vcg` is not a
routine operation — treat the blobs as frozen.

## Sample input

`read_pad()` in `sample/main.c` — **LEFT/RIGHT** toggles scene (not the D-pad
generically), **CROSS** toggles the texture, **START** quits. All edge-detected
against a `static prev_*` triple. `ioPadInit(7)` once, before the loop.

## Working order for the Quick Menu

Do not jump to the commercial-game overlay. Each tier must boot and be verified
first; the renderer work is reusable across all of them.

1. Quick Menu in-process on this sample (own `ps3_rsx2d` context, pad-driven).
2. Extend the library for real UI: alpha rect, a text backend, 720p/1080p scale.
3. `cellSysutil` `SYSTEM_MENU_OPEN/CLOSE` so the menu tracks the XMB.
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
