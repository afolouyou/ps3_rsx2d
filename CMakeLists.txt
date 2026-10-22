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
#          install-local (copies lib+headers into $PS3DK/ppu).

option(RSX2D_NIM "Build the Nim sample (requires nim(1) on PATH)" ON)

set(RSX2D_APPID "RSX2D0001" CACHE STRING "Sample pkg APPID")
set(RSX2D_TITLE "rsx2d sample" CACHE STRING "Sample pkg title")

# The Quick Menu now lives in the exPS3 umbrella project
# (exPS3/ui/quick-menu). It is built in-tree here so the sample harness keeps
# linking rsx2d_quickmenu; override this to point at another checkout.
if(NOT DEFINED RSX2D_QUICKMENU_DIR)
  get_filename_component(RSX2D_QUICKMENU_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../../exPS3/ui/quick-menu" ABSOLUTE)
endif()
if(NOT EXISTS "${RSX2D_QUICKMENU_DIR}/CMakeLists.txt")
  message(FATAL_ERROR
    "Quick Menu source not found at ${RSX2D_QUICKMENU_DIR} "
    "(set -DRSX2D_QUICKMENU_DIR=<exPS3>/ui/quick-menu)")
endif()

if(NOT DEFINED PS3DEV)
  set(PS3DEV "$ENV{PS3DEV}")
endif()
if(NOT PS3DEV)
  if(EXISTS "/opt/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc")
    set(PS3DEV "/opt/ps3dev")
  elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../sources/PS3DK/stage/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc")
    set(PS3DEV "${CMAKE_CURRENT_SOURCE_DIR}/../../sources/PS3DK/stage/ps3dev")
  else()
    set(PS3DEV "/home/folou/.local/container/arch-build/ps3dev")
  endif()
endif()
if(NOT EXISTS "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc")
  message(FATAL_ERROR "PS3DEV toolchain not found at ${PS3DEV} (run: . ./env.sh)")
endif()
if(NOT DEFINED PS3DK)
  if(EXISTS "${PS3DEV}/ps3dk/ppu")
    set(PS3DK "${PS3DEV}/ps3dk")
  else()
    set(PS3DK "${PS3DEV}")
  endif()
endif()
if(NOT EXISTS "${PS3DK}/ppu/include")
  message(FATAL_ERROR "PS3DK headers not found at ${PS3DK}/ppu/include")
endif()

add_compile_options(-Wall)
add_compile_definitions($<$<BOOL:${RSX2D_NIM}>:RSX2D_NIM>)
# External in-tree modules still name only the compiler prefix in their own
# CMake files. Make the SDK headers inherited by those targets as well.
include_directories(SYSTEM "${PS3DK}/ppu/include")

set(RSX2D_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/include" CACHE PATH
  "ps3_rsx2d public include dir for external ui modules")
set(RSX2D_QUICKMENU_BINARY "${CMAKE_BINARY_DIR}/quickmenu"
  CACHE PATH "Build dir for the external Quick Menu module")

add_subdirectory(lib)
add_subdirectory("${RSX2D_QUICKMENU_DIR}" "${RSX2D_QUICKMENU_BINARY}")
add_subdirectory(overlay)
add_subdirectory(vsh)
add_subdirectory(victim)
add_subdirectory(payload)
add_subdirectory(sample)

add_custom_target(install-local
  COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:rsx2d> ${PS3DK}/ppu/lib/libps3_rsx2d.a
  COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:rsx2d_quickmenu> ${PS3DK}/ppu/lib/libps3_rsx2d_quickmenu.a
  COMMAND ${CMAKE_COMMAND} -E copy
          ${CMAKE_CURRENT_SOURCE_DIR}/lib/include/ps3_rsx2d.h
          ${PS3DK}/ppu/include/ps3_rsx2d.h
  COMMAND ${CMAKE_COMMAND} -E copy
          ${CMAKE_CURRENT_SOURCE_DIR}/lib/include/ps3_rsx2d_ui.h
          ${PS3DK}/ppu/include/ps3_rsx2d_ui.h
  COMMAND ${CMAKE_COMMAND} -E copy
          ${RSX2D_QUICKMENU_DIR}/quickmenu.h
          ${PS3DK}/ppu/include/quickmenu.h
  COMMENT "Install rsx2d + quickmenu libs and headers into ${PS3DK}"
  DEPENDS rsx2d rsx2d_quickmenu
  VERBATIM)
