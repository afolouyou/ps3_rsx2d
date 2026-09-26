# ps3-package.cmake — PS3 packaging helpers (mirrors ps3dev/PSL1GHT ppu_rules
# for the newlib flow: elf -> strip -> sprxlinker -> make_self / fself, and
# npdrm EBOOT + PARAM.SFO -> pkg).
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