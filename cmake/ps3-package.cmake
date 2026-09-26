# ps3-package.cmake — PS3 packaging helpers (mirrors ps3dev/PSL1GHT ppu_rules
# for the newlib flow: elf -> strip -> sprxlinker -> make_self / fself, and
# npdrm EBOOT + PARAM.SFO -> pkg; plus the Lv-2 PRX flow:
# elf -> prx-gen -> fself).
#
# Requires PS3DEV/PSL1GHT paths (set by the toolchain file).

function(ps3_rsx2d_add_self _tgt)
  set(_opt ARGS TARGET NAME)
  cmake_parse_arguments(ARG "" "${_opt}" "" ${ARGN})

  if(NOT ARG_TARGET OR NOT ARG_NAME)
    message(FATAL_ERROR "ps3_rsx2d_add_self: TARGET and NAME required")
  endif()

  set(_elf $<TARGET_FILE:${ARG_TARGET}>)
  set(_stripped ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.stripped.elf)
  set(_self ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.self)
  set(_fself ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.fake.self)
  set(_strip ${PS3DEV}/ppu/bin/powerpc64-ps3-elf-strip)

  add_custom_command(OUTPUT ${_self} ${_fself}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}
    COMMAND ${_strip} $<TARGET_FILE:${ARG_TARGET}> -o ${_stripped}
    COMMAND ${PS3DEV}/bin/sprxlinker ${_stripped}
    COMMAND ${PS3DEV}/bin/fself ${_stripped} ${_fself}
    COMMAND ${PS3DEV}/bin/make_self ${_stripped} ${_self}
    DEPENDS ${ARG_TARGET}
    COMMENT "PS3 self ${ARG_NAME}"
    VERBATIM)

  add_custom_target(${ARG_TARGET}_self ALL DEPENDS ${_self})
  set(${_tgt}_SELF ${_self} PARENT_SCOPE)
  set(${_tgt}_STRIPPED ${_stripped} PARENT_SCOPE)
endfunction()

function(ps3_rsx2d_add_pkg _tgt)
  set(_one ARGS TARGET NAME ELF TITLE APPID CONTENTID ICON)
  cmake_parse_arguments(ARG "" "${_one}" "" ${ARGN})

  if(NOT ARG_TARGET OR NOT ARG_NAME OR NOT ARG_ELF)
    message(FATAL_ERROR "ps3_rsx2d_add_pkg: TARGET, NAME and ELF required")
  endif()

  set(_appid ${ARG_APPID})
  set(_contentid ${ARG_CONTENTID})
  if(NOT _contentid)
    set(_contentid "UP0001-${_appid}_00-0000000000000000")
  endif()
  set(_icon ${ARG_ICON})
  if(NOT _icon)
    set(_icon ${PS3DEV}/bin/ICON0.PNG)
  endif()

  set(_pkgdir ${CMAKE_CURRENT_BINARY_DIR}/pkg)
  set(_pkg ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.pkg)

  add_custom_command(OUTPUT ${_pkg}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${_pkgdir}/USRDIR
    COMMAND ${CMAKE_COMMAND} -E copy ${_icon} ${_pkgdir}/ICON0.PNG
    COMMAND ${PS3DEV}/bin/make_self_npdrm
            ${ARG_ELF} ${_pkgdir}/USRDIR/EBOOT.BIN ${_contentid}
    COMMAND ${PS3DEV}/bin/sfo --title "${ARG_TITLE}" --appid ${_appid}
            -f ${PS3DEV}/bin/sfo.xml ${_pkgdir}/PARAM.SFO
    COMMAND ${PS3DEV}/bin/pkg --contentid ${_contentid} ${_pkgdir}/ ${_pkg}
    DEPENDS ${ARG_TARGET} ${ARG_ELF}
    COMMENT "PS3 pkg ${ARG_NAME}"
    VERBATIM)

  add_custom_target(${ARG_TARGET}_pkg DEPENDS ${_pkg})
  set(${_tgt}_PKG ${_pkg} PARENT_SCOPE)
endfunction()

# ps3_rsx2d_add_prx — build a Loadable Lv-2 PRX (AGENTS.md tier 4) from a
# single C source and fake-sign it with fself to a .fake.sprx (the pairing
# that loads under a .fake.self / plain .self host, same as the sample's
# own .fake.self). Pipeline: crt (prx/lv2-prx.S) + source -> ld (with the
# vendored lv2-prx.specs/ld) -> prx-gen -> fself.
#
#   ps3_rsx2d_add_prx(<tgt> SOURCE <c> NAME <module> [VERSION <ver>])
#
# The 0x700000A4 relocation-segment and module-info plumbing is all prx-gen
# and the vendored crt/ld job; a PRX must not carry function bodies with
# their own TOC use beyond what module_start/stop need, and must not use
# TLS (prx-gen refuses it).
function(ps3_rsx2d_add_prx _tgt)
  set(_one ARGS SOURCE NAME VERSION)
  cmake_parse_arguments(ARG "" "${_one}" "" ${ARGN})

  if(NOT ARG_SOURCE OR NOT ARG_NAME)
    message(FATAL_ERROR "ps3_rsx2d_add_prx: SOURCE and NAME required")
  endif()
  if(NOT ARG_VERSION)
    set(ARG_VERSION 1.0)
  endif()

  set(_prx_dir ${CMAKE_SOURCE_DIR}/prx)
  set(_obj ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.o)
  set(_crt ${CMAKE_CURRENT_BINARY_DIR}/lv2-prx-crt.o)
  set(_elf ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.elf)
  set(_prx ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.prx)
  set(_sprx ${CMAKE_CURRENT_BINARY_DIR}/${ARG_NAME}.fake.sprx)
  set(_cc ${PS3DEV}/ppu/bin/powerpc64-ps3-elf-gcc)

  add_custom_command(OUTPUT ${_obj}
    COMMAND ${_cc} -c -O2 -ffreestanding
            -fno-asynchronous-unwind-tables -fno-unwind-tables
            -I${CMAKE_SOURCE_DIR}/lib/include -I${PS3DEV}/ppu/include
            ${ARG_SOURCE} -o ${_obj}
    DEPENDS ${ARG_SOURCE}
    COMMENT "PRX compile ${ARG_NAME}"
    VERBATIM)

  add_custom_command(OUTPUT ${_crt}
    COMMAND ${_cc} -c ${_prx_dir}/lv2-prx.S -o ${_crt}
    DEPENDS ${_prx_dir}/lv2-prx.S
    COMMENT "PRX crt ${ARG_NAME}"
    VERBATIM)

  # The 2.22 binutils ld needs --no-opd-optimize (bare .opd descriptors
  # would trip its OPD array check) and cannot take --no-warn-rwx-segments.
  add_custom_command(OUTPUT ${_elf}
    COMMAND ${_cc} -specs=${_prx_dir}/lv2-prx.specs -nostartfiles
            -Wl,-q -Wl,-T,${_prx_dir}/lv2-prx.ld -Wl,--no-opd-optimize
            ${_crt} ${_obj} -o ${_elf}
    DEPENDS ${_crt} ${_obj}
    COMMENT "PRX link ${ARG_NAME}"
    VERBATIM)

  add_custom_command(OUTPUT ${_prx}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/fixprx-opd.py ${_elf}
    COMMAND ${PS3DEV}/bin/prx-gen build ${_elf} -o ${_prx}
            --name ${ARG_NAME} --version ${ARG_VERSION}
    DEPENDS ${_elf}
    COMMENT "PRX fixprx-opd + prx-gen ${ARG_NAME}"
    VERBATIM)

  add_custom_command(OUTPUT ${_sprx}
    COMMAND ${PS3DEV}/bin/fself ${_prx} ${_sprx}
    DEPENDS ${_prx}
    COMMENT "PRX fake-sign ${ARG_NAME}"
    VERBATIM)

  add_custom_target(${_tgt} ALL DEPENDS ${_sprx})
  set(${_tgt}_SPRX ${_sprx} PARENT_SCOPE)
  set(${_tgt}_PRX ${_prx} PARENT_SCOPE)
endfunction()