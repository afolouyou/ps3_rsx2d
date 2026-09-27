# payload — Phase 6 hook-payload PRX. Built by ps3_rsx2d_add_prx the same
# way as the overlay: crt + source -> ld -> prx-gen -> fself (.fake.sprx).
include(${CMAKE_SOURCE_DIR}/cmake/ps3-package.cmake)

ps3_rsx2d_add_prx(rsx2d_hook_prx
  SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/payload.c
  NAME rsx2d_hook
  VERSION 1.0)