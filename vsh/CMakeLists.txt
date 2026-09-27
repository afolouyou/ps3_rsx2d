# vsh — Phase 5: minimal safe VSH/XMB plugin candidate (AGENTS.md tier 5).
# A resident Loadable Lv-2 PRX with its own raw-syscall PPU thread. Built
# by ps3_rsx2d_add_prx just like the tier-4 overlay: crt + source -> ld ->
# fixprx-opd -> prx-gen -> fself (.fake.sprx).
include(${CMAKE_SOURCE_DIR}/cmake/ps3-package.cmake)

ps3_rsx2d_add_prx(rsx2d_vsh_prx
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/vsh.c
  NAME rsx2d_vsh
  VERSION 1.0)