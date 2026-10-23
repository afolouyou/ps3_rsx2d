include(${CMAKE_SOURCE_DIR}/cmake/ps3-package.cmake)

set(RSX2D_SAMPLE_SOURCES main.c)
set(RSX2D_SAMPLE_PRESENTATION_HZ "60" CACHE STRING
    "Initial sample presentation rate (30 or 60 Hz)")
set_property(CACHE RSX2D_SAMPLE_PRESENTATION_HZ PROPERTY STRINGS 30 60)
if(NOT RSX2D_SAMPLE_PRESENTATION_HZ STREQUAL "30" AND
   NOT RSX2D_SAMPLE_PRESENTATION_HZ STREQUAL "60")
  message(FATAL_ERROR "RSX2D_SAMPLE_PRESENTATION_HZ must be 30 or 60")
endif()
add_compile_definitions(RSX2D_SAMPLE_PRESENTATION_HZ=${RSX2D_SAMPLE_PRESENTATION_HZ})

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
      COMMAND ${NIM} c --os:standalone --cpu:powerpc --mm:none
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
  ${PS3DK}/ppu/include
  ${NIM_LIB})
target_link_libraries(rsx2d_sample PRIVATE
  rsx2d rsx2d_quickmenu io rt lv2 m)

ps3_rsx2d_add_self(rsx2d_sample_self TARGET rsx2d_sample
                   NAME rsx2d_sample)
ps3_rsx2d_add_pkg(rsx2d_sample_pkg TARGET rsx2d_sample
                  NAME rsx2d_sample ELF ${rsx2d_sample_self_STRIPPED}
                  TITLE "${RSX2D_TITLE}" APPID "${RSX2D_APPID}")

# Probe build: the same sample compiled with RSX2D_PROBE, which makes it hold a
# known UI-alpha cutout on screen for tools/probe_ui_alpha.py to assert from the
# window. Separate target because RPCS3 drops the guest argv (so --selftest
# cannot be passed at runtime) and because the probe frame is not a demo frame.
add_executable(rsx2d_sample_probe ${RSX2D_SAMPLE_SOURCES})
target_compile_definitions(rsx2d_sample_probe PRIVATE RSX2D_PROBE=1)
target_include_directories(rsx2d_sample_probe PRIVATE
  ${CMAKE_SOURCE_DIR}/lib/include
  ${PS3DK}/ppu/include
  ${NIM_LIB})
target_link_libraries(rsx2d_sample_probe PRIVATE
  rsx2d rsx2d_quickmenu io rt lv2 m)
ps3_rsx2d_add_self(rsx2d_sample_probe_self TARGET rsx2d_sample_probe
                   NAME rsx2d_sample_probe)

# Interactive build: same frames, but no self-exit frame cap, so a hand-driven
# session in RPCS3 is not cut short after ~10s. Only the cap differs.
add_executable(rsx2d_sample_manual ${RSX2D_SAMPLE_SOURCES})
target_compile_definitions(rsx2d_sample_manual PRIVATE RSX2D_FRAME_CAP=0)
target_include_directories(rsx2d_sample_manual PRIVATE
  ${CMAKE_SOURCE_DIR}/lib/include
  ${PS3DK}/ppu/include
  ${NIM_LIB})
target_link_libraries(rsx2d_sample_manual PRIVATE
  rsx2d rsx2d_quickmenu io rt lv2 m)
ps3_rsx2d_add_self(rsx2d_sample_manual_self TARGET rsx2d_sample_manual
                   NAME rsx2d_sample_manual)
add_dependencies(rsx2d_sample_manual_self
  stage_rsx2d_overlay stage_rsx2d_vsh stage_rsx2d_hook stage_rsx2d_victim)

# Sub-column build: boots with the V3b second column already open on a chosen
# top-level row. RPCS3 maps injected X keys to window close, so a host-side pixel
# check cannot drive RIGHT itself; RSX2D_BOOT_SUB makes the guest open the
# sub-column on its own so tools can assert the panel's pixels directly.
add_executable(rsx2d_sample_sub ${RSX2D_SAMPLE_SOURCES})
target_compile_definitions(rsx2d_sample_sub PRIVATE RSX2D_BOOT_SUB=1)
target_include_directories(rsx2d_sample_sub PRIVATE
  ${CMAKE_SOURCE_DIR}/lib/include
  ${PS3DK}/ppu/include
  ${NIM_LIB})
target_link_libraries(rsx2d_sample_sub PRIVATE
  rsx2d rsx2d_quickmenu io rt lv2 m)
ps3_rsx2d_add_self(rsx2d_sample_sub_self TARGET rsx2d_sample_sub
                   NAME rsx2d_sample_sub)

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

# Stage the Phase-5 VSH plugin candidate PRX into the sample dir too, so
# the cooperative RPCS3 test can load it the same way as the overlay.
set(_vsh_sprx ${CMAKE_BINARY_DIR}/vsh/rsx2d_vsh.fake.sprx)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_vsh.fake.sprx
  COMMAND ${CMAKE_COMMAND} -E copy ${_vsh_sprx}
          ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_vsh.fake.sprx
  DEPENDS ${_vsh_sprx}
  COMMENT "Stage VSH plugin PRX into sample dir"
  VERBATIM)
add_custom_target(stage_rsx2d_vsh DEPENDS
  ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_vsh.fake.sprx)
add_dependencies(rsx2d_sample_self stage_rsx2d_vsh)

# Stage the Phase-6 hook payload PRX into the sample dir (same /app_home).
set(_hook_sprx ${CMAKE_BINARY_DIR}/payload/rsx2d_hook.fake.sprx)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_hook.fake.sprx
  COMMAND ${CMAKE_COMMAND} -E copy ${_hook_sprx}
          ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_hook.fake.sprx
  DEPENDS ${_hook_sprx}
  COMMENT "Stage hook payload PRX into sample dir"
  VERBATIM)
add_custom_target(stage_rsx2d_hook DEPENDS
  ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_hook.fake.sprx)
add_dependencies(rsx2d_sample_self stage_rsx2d_hook)

# Stage the Phase-6 victim PRX (import-cell TARGET module) into the sample
# dir. It must be loaded BEFORE the hook resolves cells and started AFTER,
# so the sample also stages it here.
set(_victim_sprx ${CMAKE_BINARY_DIR}/victim/rsx2d_victim.fake.sprx)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_victim.fake.sprx
  COMMAND ${CMAKE_COMMAND} -E copy ${_victim_sprx}
          ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_victim.fake.sprx
  DEPENDS ${_victim_sprx}
  COMMENT "Stage victim PRX into sample dir"
  VERBATIM)
add_custom_target(stage_rsx2d_victim DEPENDS
  ${CMAKE_CURRENT_BINARY_DIR}/rsx2d_victim.fake.sprx)
add_dependencies(rsx2d_sample_self stage_rsx2d_victim)

# Renderer-capacity build: submits exactly PS3_RSX2D_MAX_CMDS (=8192) textured
# quads in one run, exercising the command and RSX vertex-buffer limits.
add_executable(rsx2d_sample_stress ${RSX2D_SAMPLE_SOURCES})
target_compile_definitions(rsx2d_sample_stress PRIVATE RSX2D_STRESS_8192=1)
target_include_directories(rsx2d_sample_stress PRIVATE
  ${CMAKE_SOURCE_DIR}/lib/include
  ${PS3DK}/ppu/include
  ${NIM_LIB})
target_link_libraries(rsx2d_sample_stress PRIVATE
  rsx2d rsx2d_quickmenu io rt lv2 m)
ps3_rsx2d_add_self(rsx2d_sample_stress_self TARGET rsx2d_sample_stress
                   NAME rsx2d_sample_stress)
add_dependencies(rsx2d_sample_stress_self
  stage_rsx2d_overlay stage_rsx2d_vsh stage_rsx2d_hook stage_rsx2d_victim)
