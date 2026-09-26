# ps3-rsx2d-toolchain.cmake — PPU (powerpc64-ps3-elf) cross toolchain for the
# PSL1GHT ps3dev tree.
#
# Usage:
#   . ./env.sh
#   cmake -S . -B build -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=<repo>/cmake/ps3-rsx2d-toolchain.cmake
#
# Requires $PS3DEV (the PSL1GHT install prefix, e.g. <repo>/../ps3dev).

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR powerpc64)

if(NOT DEFINED PS3DEV)
  set(PS3DEV "$ENV{PS3DEV}")
endif()
if(NOT PS3DEV)
  if(EXISTS "/opt/ps3dev/ppu/bin/powerpc64-ps3-elf-gcc")
    set(PS3DEV "/opt/ps3dev")
  else()
    set(PS3DEV "$ENV{HOME}/ps3dev")
  endif()
  message(STATUS "rsx2d: PS3DEV not set, defaulting to ${PS3DEV}")
endif()
if(NOT EXISTS "${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc")
  message(FATAL_ERROR
    "rsx2d: no powerpc64-ps3-elf-gcc under ${PS3DEV}. "
    "Install the distro toolchain (yay -S --needed ps3toolchain) or export "
    "PS3DEV to a PSL1GHT install prefix.")
endif()
set(PS3DEV "${PS3DEV}" CACHE PATH "PSL1GHT/ps3dev install prefix")
set(PSL1GHT "${PS3DEV}" CACHE PATH "PSL1GHT prefix")

# PSL1GHT's gcc specs call `%:getenv(PSL1GHT)` at link time; wrap it so the
# env var is always set regardless of the caller's shell state.
set(CMAKE_C_COMPILER "${CMAKE_CURRENT_LIST_DIR}/../tools/ppu-gcc-wrapper.sh")
set(CMAKE_ASM_COMPILER ${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc)

# Cross try_compile doesn't link a runnable executable; instrument static
# builds avoid requiring the full runtime during feature probing.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH "${PS3DEV}/ppu")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

add_compile_options(-mcpu=cell -mhard-float -fmodulo-sched
                    -ffunction-sections -fdata-sections)
set(CMAKE_EXE_LINKER_FLAGS "-L${PSL1GHT}/ppu/lib" CACHE STRING "PPU link flags")