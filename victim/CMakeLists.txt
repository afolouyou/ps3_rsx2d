# victim — Phase 6: import-cell TARGET module (Split/Second stand-in). A
# Loadable Lv-2 PRX whose .lib.stub records import cellGcmSetFlip /
# cellGcmSetDisplayBuffer / cellGcmSetFlipImmediate / cellPadGetData, with
# a resident thread that polls the pad through those cells. The hook
# payload patches these cells.
include(${CMAKE_SOURCE_DIR}/cmake/ps3-package.cmake)

ps3_rsx2d_add_prx(rsx2d_victim_prx
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/victim.c
  NAME rsx2d_victim
  VERSION 1.0)