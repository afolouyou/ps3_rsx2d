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

### PS3DK source-stage prefix

This workspace also accepts PS3DK's split layout directly: the compiler lives
at `PS3DEV/ppu`, while SDK headers, archives and packaging runtime live at
`PS3DEV/ps3dk`. `env.sh` and the CMake toolchain auto-detect the adjacent
`sources/PS3DK/stage/ps3dev` prefix; no symlink-overlay is needed.

After rebuilding PSL1GHT into that prefix, refresh the native Lv-2 runtime
before making a SELF:

```sh
cd ../../sources/PS3DK
./scripts/build-runtime-lv2.sh
make -C tools/sprx-linker install PS3DEV="$PWD/stage/ps3dev" PS3DK="$PWD/stage/ps3dev/ps3dk"
```

The runtime replacement is mandatory: the legacy `lv2-crti.o` saves LR as a
32-bit value but restores it as 64-bit, so RPCS3 faults immediately after
`_init`. The native CRT and matching `sprxlinker` produce a bootable compact-
OPD SELF.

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

### Automated pixel probes

Because the guest can neither be given input nor read back its own framebuffer,
the two rendering properties that are easy to break silently are checked by
build-time probe variants that assert their own pixels **from the window**:

| Target | Define | Asserts | Tool |
| --- | --- | --- | --- |
| `rsx2d_sample_probe_self` | `RSX2D_PROBE` | UI-atlas cutout + constant alpha | `tools/probe_ui_alpha.py` |
| `rsx2d_sample_sub_self` | `RSX2D_BOOT_SUB` | V3b second column geometry | `tools/probe_sub_column.py` |

```sh
XDG_CACHE_HOME=$PWD/../../.cache python3 tools/probe_ui_alpha.py \
  build/sample/rsx2d_sample_probe.self
XDG_CACHE_HOME=$PWD/../../.cache python3 tools/probe_sub_column.py \
  build/sample/rsx2d_sample_sub.self
```

- The guest is the only reliable **sync point**: each probe prints a marker to
  `TTY.log` when it is holding its pattern, and the tool captures on that marker
  plus ~1s. Do not substitute a fixed sleep — the sample auto-exits after 600
  frames (~10s), so a later capture finds no window and fails for the wrong
  reason.
- `RSX2D_BOOT_SUB=<row index>` boots with that row's sub-column already open,
  because `xdotool key` cannot drive RIGHT (see the gotchas above).
- `probe_sub_column.py` asserts **structure**, not a single constant: the panel
  is alpha-blended over the animated scene, so the absolute pixel varies. It
  checks the column is at the exact `qm_draw` x-range, that the `u`-wide gap
  before it is unpainted, that nothing bleeds past its right edge, and that
  both columns use the same glass. It must **fail** on a plain
  `rsx2d_sample.self` capture — verify that when touching it, or the probe is
  vacuous.

## Architecture

- **Singleton, no opaque context.** `ps3_rsx2d_init(host_addr, host_size)` takes
  the app's own `memalign`'d region (sample uses 32 MiB); buffers and texture are
  carved from it. No `malloc` in the library.
- **Command list API.** The app fills `ps3_rsx2d_cmd[]` each frame and
  `ps3_rsx2d_draw()` preserves submission order as contiguous compatible GPU runs: opaque fill quads
  (`FILL_RECT`, 7 floats/vertex, blend **off**), translucent quads
  (`BLEND_RECT`, color `0xAARRGGBB`, drawn in per-alpha runs via constant-color
  blending), then textured quads (`TEXTURED_QUAD`, 9 floats/vertex, half-float
  UVs in `PS3_RSX2D_UV_SCALE=4096` units, point-sampled for pixel-art sprites, src-alpha blend, `A8R8G8B8` LINEAR),
  and finally UI-atlas textured quads (`TEXTURED_QUAD_UI`, same vertex
  layout, sampling the *second* texture — see below).
  A run changes pipeline only when its submitted kind/alpha changes; callers
  submit background-to-foreground, enabling layer order and y-sort.
- **Presentation cadence is separate from simulation.** `ps3_rsx2d_present(id)`
  gates presentation on `gcmGetVBlankCount()`: 60 FPS presents every vblank and
  30 FPS every second vblank. `ps3_rsx2d_set_presentation_hz()` changes the
  cadence at a frame boundary; `ps3_rsx2d_set_flip_mode()` selects VSYNC or
  HSYNC. HSYNC is **not** a 30 Hz mode. The game's simulation clock remains
  independent and should use fixed steps.
- **Two texture slots, one pipeline.** `ps3_rsx2d_set_texture()` owns the
  scene sprite atlas; `ps3_rsx2d_set_ui_texture()` owns a second, independent
  RGBA atlas for `TEXTURED_QUAD_UI`. Two reasons it is a separate allocation
  rather than a second region of one atlas: each pass consumes only its own
  `kind` and draws from its own vertex array, so the two command sets can
  never interleave or resolve their UVs against the wrong pixels; and a UI
  icon sheet keeps its own lifetime. The UI pass runs **last** (above the
  scene sprites) and reuses the same shader pair and texture unit 0, reloaded
  between the two draws — so there is no new pipeline state, and a frame
  with no UI quads pays nothing. Verified on RPCS3: a UI quad drawn exactly
  over a scene sprite shows only UI-atlas pixels (no checkerboard bleed), and
  a half-UV UI quad shows the matching atlas quadrant. A pass whose texture
  was never set is skipped, same as `TEXTURED_QUAD` before `set_texture()`.
  **That smoke used an all-opaque quadrant atlas, so it proved the slot and the
  UVs but said nothing about alpha** — the first shaped (white-on-alpha) sheet
  rendered as solid white squares. When touching this pass, probe with a sheet
  that has real alpha, not an opaque one.
- **`TEXTURED_QUAD_UI` is the alpha-cutout kind; `TEXTURED_QUAD` is opaque.**
  `emit_texquad()` takes a `use_alpha` flag: the sprite pass passes 0 and pins
  the vertex alpha to 1.0f, the UI pass passes 1 and uses the alpha byte of
  `cmd->color` (0xAARRGGBB). The split is deliberate and backward compatible —
  the scene sprite callers pass a bare `0xRRGGBB` and would go fully transparent
  if the sprite pass suddenly honored alpha, so the new kind was given the
  meaningful semantics instead of re-validating the old one. RGB is a tint
  multiplier in both (`shaders/tex.fcg` is `oColor = texel * color`), so a
  white-on-alpha icon sheet is tinted entirely from the command color.
- **The UI cutout is a shader discard, and the UI fade is a blend constant.**
  Because `SRC_ALPHA` is a trap on RPCS3 (bullet below), a UI quad gets its
  shape from a *second* fragment program, `shaders/texui.fcg` — byte-identical
  to `tex.fcg` plus `if (texel.a < 0.5f) discard;` — so the shape comes from the
  shader, not the blender. The command alpha then rides
  `NV4097_SET_BLEND_COLOR` as `GCM_CONSTANT_ALPHA`/
  `GCM_ONE_MINUS_CONSTANT_ALPHA`, grouped into one draw per distinct alpha byte
  exactly like `BLEND_RECT`. Both programs stay resident for the life of the
  context because one frame uses each. There is no hardware alpha-test path:
  ps3dev has no `rsxSetAlphaFunc`, only the raw `NV40TCL_n_*` registers, so a
  shader discard is the portable choice. The cutout is therefore a hard 1-bit
  edge, not an antialiased one — the right trade for crisp XMB-style icons.
  Cross-check that pins it down on RPCS3: an icon at command alpha `0xc0` over
  the dark panel peaks at 203px, matching `0.25*40 + 0.75*255` for a constant
  alpha of 0.75. A `SRC_ALPHA` draw would have peaked at a flat 255.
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
- **The Quick Menu module now lives in the exPS3 umbrella project**
  (`<exPS3>/ui/quick-menu`), built as `rsx2d_quickmenu` there and consumed
  in-tree by this sample via `RSX2D_QUICKMENU_DIR` (defaults to
  `../../exPS3/ui/quick-menu`, overridable). Do not add a `lib/quickmenu`
  copy back here; change the module at its new home. Quick Menu V3 (side
  panel/sub-columns and an icon sprite-sheet) is the planned consumer of the
  `TEXTURED_QUAD_UI` slot above; V2.5 is monochrome by design, so do not add
  icons to it.
- **One UI unit per 360px of frame height:** `ps3_rsx2d_ui_scale_for_height`
  returns 720p→2, 1080p→3 (clamped 1..4). Menus built in units (see
  `qm_metrics`) keep identical proportions across resolutions. V2.5 text scale
  is **decoupled from the layout unit**: the Quick Menu renders body/footer at
  fixed scale 1 (the baked font is Liberation Sans ~14pt, cell 15x14) and only
  the layout `u` grows with resolution. Text always composites as
  `BLEND_RECT`, so its alpha byte is per-command and blends correctly.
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
`tex.vcg|fcg` for the sprite pass, `texui.fcg` for the UI pass) and are compiled
by `tools/gen_shaders.py`
(`CGCOMP=/opt/ps3dev/bin/cgcomp tools/gen_shaders.py`), which emits the
`lib/src/{color,tex,texui}_{vpo,fpo}.h` headers. cgcomp **takes the output path as a
positional argument** (`-v src.vcg out.vpo`, `-f src.fcg out.fpo`); `-o` exits 0
and silently writes nothing. `cgcomp -d <src> <out>` dumps the NV assembly to
`<out>.dump`. Cg conventions used here: inputs named `position` (float3:
POSITION), `color` (float4: COLOR0), `texcoord` (float2: TEXCOORD0), fragment
`uniform sampler2D texture`, output `oColor : COLOR0`, fp40/vp40 profiles.
`discard` compiles fine on this cgcomp (`texui.fcg` is 176 bytes).
After regenerating a header, update the `PS3_RSX2D_*_WORDS` macros in
`lib/src/ps3_rsx2d.c` to `((<py_bytes> + 3u) / 4u)` — sizes are
160/80/192/128/176 for rect_vp/rect_fp/tex_vp/tex_fp/texui_fp. Those blob
arrays are sized with zero slack, so a stale macro is a buffer overflow.

## Sample input

`read_pad()` in `sample/main.c` — **L1/R1** opens/closes the Quick Menu (which
**defaults to open at boot**), **UP/DOWN** moves the selected item and are passed
as *held* state so the menu's own auto-repeat (400ms delay / 90ms rate) scrolls
continuously; **LEFT/RIGHT** are held too and cycle the value on `QM_KIND_CYCLE`
rows; **CROSS** activates the selected `ACTION`/`CYCLE` row while the menu is
open and doubles as the sample's texture toggle only when the menu is closed;
**CIRCLE / TRIANGLE** close, **SELECT** switches the sample between 30 and 60
Hz presentation, and **START** quits. All other buttons are
edge-detected against a `static prev_*` triple. `ioPadInit(7)` once, before the
loop. The library never touches input.

## Quick Menu v2 (item model)

The Quick Menu module (`<exPS3>/ui/quick-menu`) is the PS4-style panel over a
fixed translucent glass — PS3 has no API to read the user's theme, so the look
is a fixed neutral near-black (`QM_COL_PANEL 0xe0141a21`, opacity preset via
`quickmenu.opacity_pct`, 60/75/90). Items are a richer model than the old
`name`+`enabled` pair:

- kind: `QM_KIND_ACTION` (fires `activated`), `QM_KIND_TOGGLE`/`CYCLE`
  (mutate their own `on`/`option`, report `changed`, never `activated`),
  `QM_KIND_LABEL` and `QM_KIND_SEPARATOR` (nav skips both).
- state: `ENABLED`, `DISABLED`, `UNAVAILABLE` (selectable but refuses
  activation — honest on RPCS3 for the PSN rows), `HIDDEN` (skipped by nav),
  `MOCK` (selectable; host reports the backend gap, e.g. screenshot/sound).
- `qm_item.cap` is a documentary `QM_CAP_*` bitmask (NP/TROPHY/SCREENSHOT/
  SYSPARAM/SYSCONF/VSH_ONLY/HW_ONLY/LOCAL).
- Nav wraps and skips separators/labels/hidden; the list auto-scrolls so the
  selected row is always visible, and the footer is `user` + `status_text` +
  an X/O-adaptive `hint_text` built from
  `SYSUTIL_SYSTEMPARAM_ID_ENTER_BUTTON_ASSIGN`.

The sample rows mirror the agreed PS3 list (`Resume`, `Sound / Devices`,
`Split/Second`, separators, `Messages`, `Online Friends`, `Trophies`,
`Screenshot`, `Online Status`, `Profile`, `Quit Game`, then `Customize` =
panel opacity and `Panel Side` as CYCLE rows that drive the panel for real).
`Quit Game` is active: activating it ends the loop. sysutil values flow in:
`CURRENT_USERNAME` → footer + `Profile` value; `ENTER_BUTTON_ASSIGN` → hints;
`CURRENT_USER_HAS_NP_ACCOUNT` → `status_text`.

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

## Phase 6 — import-cell hook payload (tier 5 done, tier 6 built)

The repo already carries the pieces for the commercial-game overlay tier:

- `payload/payload.c` — pure-asm loadable Lv-2 PRX (`rsx2d_hook.sprx`) that
  patches **import cells** in a target module. Cell anatomy: each imported
  function has a 4-byte cell in `.data` holding an OPD pointer `{code, toc}`;
  the import stub does `lwz r12,cell; lwz r12,0(r12); lwz rtoc,4(r12); bctr`.
  Rewriting the cell to point at an OPD whose [0] is our trampoline redirects
  exactly one import, leak-free; the original is saved (`+0x08 saved`) for
  restore/chaining. **Pure asm: no GOT/TOC reads, no TLS** (same reason as
  `rsx2d_vsh.c`).
- `sample/main.c` `hook_scan_module`/`hook_resolve_cells` — resolve the cells
  from the module's `.lib.stub` records (44-byte records: size==44,
  `attrs&0xff==0x0009`, `num_func` 1..64, `num_var`≤16, `num_tlsvar`≤4,
  `fnids_ptr`/`cells_ptr` in-span and 4-aligned), matching FNIDs. Segment scan
  **skips segments with `memsize > 0x80000`** or the resolve hangs inside
  RPCS3's interpreter.
- `victim/victim.c` — a stand-in for a game EBOOT with hand-written imports of
  `cellGcmSys` (cellGcmSetFlip `0xdc09357e`, cellGcmSetDisplayBuffer
  `0xa53d12ae`, cellGcmSetFlipImmediate `0xacee8542`), `sys_io` (cellPadGetData
  `0x8b72cda1`) and `sysPrxForUser` (thread create/join), plus a resident pad
  thread. Loaded *before* the hook, started *after* it, so its cells are already
  resolved and listable (`sysPrxGetModuleList` on RPCS3 **excludes the SELF**).
- ABI (`lib/include/rsx2d_hook.h`): `RSX2D_HOOK_SIZE` **0x64** =
  `sizeof(rsx2d_hook_api)`; cells at `+0x20+16i` (`+0 cell_addr, +4 fnid, +8
  saved, +12 calls`), `ctx_gcm` at `+0x1c`. `module_start` gate is
  `cmpldi r3,0x60 / blt` + `cmpdi r4,0 / beq` + stores the **actual** size
  passed — the gate is intentionally below `sizeof` so padding never trips it.
  Do NOT tighten it to 0x64 blindly; host passes `sizeof(hook_api)`.

**Validated 2026-09-26** (RPCS3 0.0.42-19931, harness): `[HOOK] HOOK OK
installed=4` — all four cells patched; the victim's pad thread ran for the whole
looping sample and every call went through the trampoline
(`[HOOK] stop pad=9837` vs `[VM] stop pad_in=9839`), chained to the original
RPCS3 `cellPadGetData` without a crash; `module_stop` restored (`inst=0`);
zero access violations; process exited cleanly. The GCM slots stay installed but
are never called in the harness (the victim only pads), so `ctx` capture and
flip/disp counters are exercised only on real hardware — the trampoline asm is
shared, so the mechanism is proven by the pad path.

Known benign warts: RPCS3 logs `Unregistered function called (LR=0x3…)` when a
module's resident thread is resumed one straggler instruction after unload at
exit (the same race the deterministic drain handles — harmless, it happens while
the process is already quitting).

## Safety gates

Keep hard bounds on command count, vertex count, texture size and framebuffer
count. Progression: build → RPCS3 boot → basic render/input → alpha/texture →
long stress runs → real hardware. Re-verify the histogram after every change to
the render path; a silently blank framebuffer is the common failure here.
