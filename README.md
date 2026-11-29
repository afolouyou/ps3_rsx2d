# ps3_rsx2d

A small RSX renderer for the PS3, plus the RPCS3 harness used to develop
against it, an Lv-2 import-cell hook, and a Nim framing layer.

It is the rendering side of [exPS3](../exPS3), which supplies the Quick Menu
module and pulls this repo in as a symlink (`RSX2D_QUICKMENU_DIR`). The two
repos are kept separate on purpose: a change to the menu's code belongs in
exPS3, a change to the primitives it draws with belongs here.

## What is here

```
lib/          the renderer, UI primitives, baked font and icon atlas
sample/       the runnable RPCS3 harness, plus probe variants
shaders/      GLSL used by the UI/textured paths
overlay/      Lv-2 overlay PRX
vsh/          cooperative VSH plugin
victim/       TARGET module used as an import-cell hook victim
payload/      the hook payload PRX
nim/          Nim bindings (RSX2D_NIM)
tools/        font/icon generators and host-side pixel probes
```

## Build

```sh
source ./env.sh                                    # or export PS3DEV yourself
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/ps3-rsx2d-toolchain.cmake \
  -DRSX2D_QUICKMENU_DIR=../../exPS3/ui/quick-menu
cmake --build build
```

`RSX2D_QUICKMENU_DIR` defaults to `../../exPS3/ui/quick-menu`.

The stock PPC64 PSL1GHT lane initializes GCM through the public local-context
wrapper and selects `GCM_DEFAULT_FIFO_MODE_CONDITIONAL` before initialization.
This avoids a textured-vertex-program FIFO stall seen with RPCS3's default
FIFO mode. The legacy 32-bit SDK path keeps `rsxInit()`.

## Sample variants

`sample/` builds the same frames under different defines, because RPCS3 drops
guest argv and cannot be driven by synthetic input:

- `rsx2d_sample_self` — the normal harness (also `rsx2d_sample_pkg`).
- `rsx2d_sample_manual_self` — no self-exit frame cap, for a hand-driven session.
- `rsx2d_sample_probe_self` — holds a known alpha cutout; `tools/probe_ui_alpha.py`
  asserts it from the window.
- `rsx2d_sample_sub_self` — boots with a sub-column already open;
  `tools/probe_sub_column.py` asserts its geometry.

## Presentation cadence

`ps3_rsx2d_present()` extends the old `ps3_rsx2d_flip()` path with a
vblank-gated presentation rate. `ps3_rsx2d_set_presentation_hz(30)` presents
every second vblank; `60` presents every vblank. The simulation can run at a
different fixed rate, so 30 FPS rendering does not slow down game time.

`ps3_rsx2d_set_flip_mode()` selects `GCM_FLIP_VSYNC` (default) or
`GCM_FLIP_HSYNC`. HSYNC is a synchronization choice, not a 30 Hz switch.

## Notes

`AGENTS.md` documents the layout in depth, and in particular the emulator
limitations that are easy to trip over: guest-side framebuffer reads come back
as zeros, injected X keys are mapped to window close, and guest `stderr` only
reaches `TTY.log`. Rendering here is validated by probing the emulator window's
pixels, not by reading the guest's own memory.

## License

No license file yet — the vendored icon fonts have their own attribution, see
`exPS3/ui/quick-menu/icons/ATTRIBUTION.md`.
