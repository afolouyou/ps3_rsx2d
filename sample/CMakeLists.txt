include(${CMAKE_SOURCE_DIR}/cmake/ps3-package.cmake)

set(RSX2D_SAMPLE_SOURCES main.c)

if(RSX2D_NIM)
  find_program(NIM nim)
  if(NOT NIM)
    message(WARNING "RSX2D_NIM=ON but nim(1) not found; building C-only sample")
  else()
    get_filename_component(_nim_bin_dir "${NIM}" DIRECTORY)
    get_filename_component(_nim_root "${_nim_bin_dir}" DIRECTORY)
    set(NIM_LIB "${_nim_root}/lib/nim/lib")
    if(NOT IS_DIRECTORY "${NIM_LIB}")
      foreach(_cand "/usr/lib/nim/lib" "/usr/local/lib/nim/lib")
        if(IS_DIRECTORY "${_cand}")
          set(NIM_LIB "${_cand}")
          break()
        endif()
      endforeach()
    endif()
    if(NOT IS_DIRECTORY "${NIM_LIB}")
      message(FATAL_ERROR "RSX2D_NIM=ON but Nim stdlib not found in ${NIM_LIB}")
    endif()
    message(STATUS "rsx2d: Nim ${NIM} (lib ${NIM_LIB})")

    set(NIMCACHE "${CMAKE_CURRENT_BINARY_DIR}/nimcache")
    set(NIMC "${NIMCACHE}/@msample.nim.c")
    add_custom_command(OUTPUT ${NIMC}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${NIMCACHE}
      COMMAND ${NIM} c --os:standalone --cpu:powerpc64 --mm:none
              --noMain:on --checks:off --compileOnly:on
              --nimcache:${NIMCACHE} --lib:${NIM_LIB} --hints:off
              ${CMAKE_CURRENT_SOURCE_DIR}/../nim/sample.nim
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../nim/sample.nim
              ${CMAKE_CURRENT_SOURCE_DIR}/../nim/ps3_rsx2d.nim
              ${CMAKE_CURRENT_SOURCE_DIR}/../nim/panicoverride.nim
      COMMENT "Compiling Nim frame-builder (sample.nim -> @msample.nim.c)"
      VERBATIM)
    list(APPEND RSX2D_SAMPLE_SOURCES ${NIMC})
  endif()
endif()

add_executable(rsx2d_sample ${RSX2D_SAMPLE_SOURCES})
target_include_directories(rsx2d_sample PRIVATE
  ${CMAKE_SOURCE_DIR}/lib/include
  ${CMAKE_SOURCE_DIR}/lib/quickmenu
  ${PS3DEV}/ppu/include
  ${NIM_LIB})
target_link_libraries(rsx2d_sample PRIVATE
  rsx2d rsx2d_quickmenu io rt lv2 m)

ps3_rsx2d_add_self(rsx2d_sample_self TARGET rsx2d_sample
                   NAME rsx2d_sample)
ps3_rsx2d_add_pkg(rsx2d_sample_pkg TARGET rsx2d_sample
                  NAME rsx2d_sample ELF ${rsx2d_sample_self_STRIPPED}
                  TITLE "${RSX2D_TITLE}" APPID "${RSX2D_APPID}")

# Stage the overlay PRX next to the booted executable: RPCS3 maps the
# directory of the loaded file to /app_home, so sysPrxLoadModule finds
# "/app_home/rsx2d_overlay.fake.sprx" here.
set(_overlay_sprx ${CMAKE_BINARY_DIR}/overlay/rsx2d_overlay.fake.sprx)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_overlay.fake.sprx
  COMMAND ${CMAKE_COMMAND} -E copy ${_overlay_sprx}
          ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_overlay.fake.sprx
  DEPENDS ${_overlay_sprx}
  COMMENT "Stage overlay PRX into sample dir"
  VERBATIM)
add_custom_target(stage_rsx2d_overlay DEPENDS
  ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_overlay.fake.sprx)
add_dependencies(rsx2d_sample_self stage_rsx2d_overlay)