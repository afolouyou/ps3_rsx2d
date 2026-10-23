## Low-level bindings for libps3_rsx2d (see lib/include/ps3_rsx2d.h).
##
## Compile contract (matches the C side):
##   --os:standalone --cpu:powerpc --mm:none --noMain:on
## PS3DK's PPU target is ELF64 + ILP32: use Nim's 32-bit `powerpc` model so
## its generated C agrees with the PPU compiler's 32-bit C pointers.

type
  Fb* {.bycopy.} = object            ## framebuffer slot (ps3_rsx2d_fb)
    width*: cint
    height*: cint
    id*: cint
    pixels*: ptr uint32             ## C field `ptr`; `ptr` is a Nim keyword
    offset*: uint32

  Cmd* {.bycopy.} = object           ## command slot (ps3_rsx2d_cmd)
    kind*: uint32
    x*, y*, w*, h*, u0*, v0*, u1*, v1*: cint
    color*: uint32

const
  CmdFillRect* = 1'u32
  CmdTexQuad* = 2'u32
  CmdBlendRect* = 3'u32
  CmdTexQuadUi* = 4'u32
  CmdTexQuadAlpha* = 5'u32
  CmdSetClip* = 6'u32
  CmdResetClip* = 7'u32
  UVScale* = 1024'u32
  TextureSlotShift* = 8'u32

  Presentation30Hz* = 30
  Presentation60Hz* = 60

  ## Values from <rsx/gcm_sys.h>.
  FlipHsync* = 1'u32
  FlipVsync* = 2'u32

proc initLib*(host: pointer, size: uint32): cint {.importc: "ps3_rsx2d_init", cdecl.}
proc shutdownLib*() {.importc: "ps3_rsx2d_shutdown", cdecl.}
proc getResolution*(w: ptr uint16, h: ptr uint16): cint {.importc: "ps3_rsx2d_get_resolution", cdecl.}
proc addFramebuffer*(fb: ptr Fb, w: uint16, h: uint16, id: cint): cint {.importc: "ps3_rsx2d_add_framebuffer", cdecl.}
proc bindFramebuffer*(fb: ptr Fb) {.importc: "ps3_rsx2d_bind_framebuffer", cdecl.}
proc clear*(color: uint32) {.importc: "ps3_rsx2d_clear", cdecl.}
proc draw*(cmds: ptr Cmd, count: cint) {.importc: "ps3_rsx2d_draw", cdecl.}
proc flip*(id: cint) {.importc: "ps3_rsx2d_flip", cdecl.}
proc present*(id: cint): cint {.importc: "ps3_rsx2d_present", cdecl.}
proc waitFlip*() {.importc: "ps3_rsx2d_wait_flip", cdecl.}
proc setPresentationHz*(hz: cint): cint {.importc: "ps3_rsx2d_set_presentation_hz", cdecl.}
proc getPresentationHz*(): cint {.importc: "ps3_rsx2d_get_presentation_hz", cdecl.}
proc setFlipMode*(mode: uint32): cint {.importc: "ps3_rsx2d_set_flip_mode", cdecl.}
proc getFlipMode*(): uint32 {.importc: "ps3_rsx2d_get_flip_mode", cdecl.}
proc setTexture*(w: cint, h: cint, rgba: pointer): cint {.importc: "ps3_rsx2d_set_texture", cdecl.}
proc setTextureSlot*(slot, w, h: cint, rgba: pointer): cint {.importc: "ps3_rsx2d_set_texture_slot", cdecl.}
proc clearTexture*() {.importc: "ps3_rsx2d_clear_texture", cdecl.}
proc setUiTexture*(w: cint, h: cint, rgba: pointer): cint {.importc: "ps3_rsx2d_set_ui_texture", cdecl.}
proc clearUiTexture*() {.importc: "ps3_rsx2d_clear_ui_texture", cdecl.}

proc putRect*(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdFillRect, x: x, y: y, w: w, h: h,
                u0: 0, v0: 0, u1: 0, v1: 0, color: color)

proc putQuad*(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint,
              u0, v0, u1, v1: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdTexQuad, x: x, y: y, w: w, h: h,
                u0: u0, v0: v0, u1: u1, v1: v1, color: color)

## Quad sampling the second, UI-owned atlas (drawn above the sprite pass).
proc putQuadUi*(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint,
                u0, v0, u1, v1: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdTexQuadUi, x: x, y: y, w: w, h: h,
                u0: u0, v0: v0, u1: u1, v1: v1, color: color)

proc putQuadAlpha*(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint,
                   u0, v0, u1, v1: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdTexQuadAlpha, x: x, y: y, w: w, h: h,
                u0: u0, v0: v0, u1: u1, v1: v1, color: color)

proc putClip*(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint) =
  cmds[i] = Cmd(kind: CmdSetClip, x: x, y: y, w: w, h: h,
                u0: 0, v0: 0, u1: 0, v1: 0, color: 0)

proc putResetClip*(cmds: ptr UncheckedArray[Cmd], i: int) =
  cmds[i] = Cmd(kind: CmdResetClip, x: 0, y: 0, w: 0, h: 0,
                u0: 0, v0: 0, u1: 0, v1: 0, color: 0)

proc putBlend*(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint,
               argb: uint32) =
  cmds[i] = Cmd(kind: CmdBlendRect, x: x, y: y, w: w, h: h,
                u0: 0, v0: 0, u1: 0, v1: 0, color: argb)

proc uiScaleForHeight*(res_h: uint32): cint {.importc: "ps3_rsx2d_ui_scale_for_height", cdecl.}
proc uiFill*(cmds: ptr Cmd, i, max: cint, x, y, w, h: cint, rgb: uint32): cint
  {.importc: "ps3_rsx2d_ui_fill", cdecl.}
proc uiBlend*(cmds: ptr Cmd, i, max: cint, x, y, w, h: cint, argb: uint32): cint
  {.importc: "ps3_rsx2d_ui_blend", cdecl.}
proc uiTextWidth*(s: cstring, scale: cint): cint {.importc: "ps3_rsx2d_ui_text_width", cdecl.}
proc uiTextHeight*(scale: cint): cint {.importc: "ps3_rsx2d_ui_text_height", cdecl.}
proc uiText*(cmds: ptr Cmd, i, max: cint, x, y: cint, s: cstring, scale: cint,
             argb: uint32): cint {.importc: "ps3_rsx2d_ui_text", cdecl.}
