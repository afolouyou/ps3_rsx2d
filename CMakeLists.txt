cmake_minimum_required(VERSION 3.20)

project(ps3_rsx2d VERSION 0.1.0 LANGUAGES C ASM)

# rsx2d — tiny 2D renderer for the PS3 RSX (PSL1GHT ps3dev toolchain).
#
# Configure (from the repo root, after sourcing env.sh):
#   cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ps3-rsx2d-toolchain.cmake
#   cmake --build build
#   ninja -C build rsx2d_sample_pkg     # or: cmake --build build --target rsx2d_sample_pkg
#
# Targets: rsx2d (static lib), rsx2d_quickmenu (UI layer),
#          rsx2d_sample (SELF), rsx2d_sample_pkg (NPDRM pkg),
#          install-local (copies lib+headers into $PS3DEV/ppu).

option(RSX2D_NIM "Build the Nim sample (requires nim(1) on PATH)" ON)

set(RSX2D_APPID "RSX2D0001" CACHE STRING "Sample pkg APPID")
set(RSX2D_TITLE "rsx2d sample" CACHE STRING "Sample pkg title")

if(NOT DEFINED PS3DEV)
  set(PS3DEV "$ENV{PS3DEV}")
endif()
if(NOT PS3DEV)
  if(EXISTS "/opt/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc")
    set(PS3DEV "/opt/ps3dev")
  else()
    set(PS3DEV "/home/folou/.local/container/arch-build/ps3dev")
  endif()
endif()
if(NOT EXISTS "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc")
  message(FATAL_ERROR "PS3DEV toolchain not found at ${PS3DEV} (run: . ./env.sh)")
endif()

add_compile_options(-Wall)
add_compile_definitions($<$<BOOL:${RSX2D_NIM}>:RSX2D_NIM>)

add_subdirectory(lib)
add_subdirectory(overlay)
add_subdirectory(sample)

add_custom_target(install-local
  COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:rsx2d> ${PS3DEV}/ppu/lib/libps3_rsx2d.a
  COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:rsx2d_quickmenu> ${PS3DEV}/ppu/lib/libps3_rsx2d_quickmenu.a
  COMMAND ${CMAKE_COMMAND} -E copy
          ${CMAKE_CURRENT_SOURCE_DIR}/lib/include/ps3_rsx2d.h
          ${PS3DEV}/ppu/include/ps3_rsx2d.h
  COMMAND ${CMAKE_COMMAND} -E copy
          ${CMAKE_CURRENT_SOURCE_DIR}/lib/include/ps3_rsx2d_ui.h
          ${PS3DEV}/ppu/include/ps3_rsx2d_ui.h
  COMMAND ${CMAKE_COMMAND} -E copy
          ${CMAKE_CURRENT_SOURCE_DIR}/lib/quickmenu/quickmenu.h
          ${PS3DEV}/ppu/include/quickmenu.h
  COMMENT "Install rsx2d + quickmenu libs and headers into ${PS3DEV}"
  DEPENDS rsx2d rsx2d_quickmenu
  VERBATIM)