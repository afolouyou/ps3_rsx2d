# overlay — Loadable Lv-2 PRX module (AGENTS.md tier 4). Built by
# ps3_rsx2d_add_prx: crt + source -> ld -> prx-gen -> fself (.fake.sprx).
include(${CMAKE_SOURCE_DIR}/cmake/ps3-package.cmake)

ps3_rsx2d_add_prx(rsx2d_overlay_prx
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/overlay.c
  NAME rsx2d_overlay
  VERSION 1.0)