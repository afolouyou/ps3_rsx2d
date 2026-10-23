## Nim-side frame builder linked into the C sample (see sample/main.c:
## called under #ifdef RSX2D_NIM). Proves the lib is usable from Nim with
## no runtime/GC and no main loop of its own.

import ./ps3_rsx2d

proc putRect(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdFillRect, x: x, y: y, w: w, h: h,
                u0: 0, v0: 0, u1: 0, v1: 0, color: color)

proc putQuad(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint,
             u0, v0, u1, v1: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdTexQuad, x: x, y: y, w: w, h: h,
                u0: u0, v0: v0, u1: u1, v1: v1, color: color)

proc putQuadAlpha(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint,
                  u0, v0, u1, v1: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdTexQuadAlpha, x: x, y: y, w: w, h: h,
                u0: u0, v0: v0, u1: u1, v1: v1, color: color)

proc putQuadAtlas(cmds: ptr UncheckedArray[Cmd], i: int, atlas: uint32,
                  x, y, w, h, u0, v0, u1, v1: cint, color: uint32) =
  cmds[i] = Cmd(kind: CmdTexQuad or ((atlas + 1'u32) shl TextureSlotShift),
                x: x, y: y, w: w, h: h, u0: u0, v0: v0, u1: u1, v1: v1, color: color)

proc putClip(cmds: ptr UncheckedArray[Cmd], i: int, x, y, w, h: cint) =
  cmds[i] = Cmd(kind: CmdSetClip, x: x, y: y, w: w, h: h,
                u0: 0, v0: 0, u1: 0, v1: 0, color: 0)

proc putResetClip(cmds: ptr UncheckedArray[Cmd], i: int) =
  cmds[i] = Cmd(kind: CmdResetClip, x: 0, y: 0, w: 0, h: 0,
                u0: 0, v0: 0, u1: 0, v1: 0, color: 0)

proc rsx2d_nim_frame*(cmds: ptr Cmd, max_cmds: cint): cint {.exportc.} =
  var i = 0
  if max_cmds < 2:
    return 0
  let arr = cast[ptr UncheckedArray[Cmd]](cmds)
  putRect(arr, i, 160.cint, 380.cint, 180.cint, 96.cint, 0x007a3050'u32)
  inc i
  putQuad(arr, i, 520.cint, 380.cint, 128.cint, 128.cint,
          0.cint, 0.cint, 512.cint, 512.cint, 0xffffff'u32)
  inc i
  let textEnd = uiText(cmds, i.cint, max_cmds, 178.cint, 398.cint,
                       "Nim ILP32".cstring, 1.cint, 0xe0ffffff'u32)
  if textEnd > i.cint:
    i = int(textEnd)
  if i < int(max_cmds):
    putQuadAlpha(arr, i, 680.cint, 380.cint, 128.cint, 128.cint,
                 0.cint, 0.cint, 512.cint, 512.cint, 0x804080ff'u32)
    inc i
  if i + 2 < int(max_cmds):
    putClip(arr, i, 840.cint, 380.cint, 64.cint, 128.cint)
    inc i
    putQuadAtlas(arr, i, 2'u32, 840.cint, 380.cint, 128.cint, 128.cint,
                 0.cint, 0.cint, 512.cint, 512.cint, 0xffffff'u32)
    inc i
    putResetClip(arr, i)
    inc i
  result = i.cint

proc rsx2d_nim_tag*(): cstring {.exportc.} =
  "nim ILP32 live"
