# Quick Menu — the UI layer that sits on top of the rsx2d renderer.
# Deliberately separate from the renderer: the renderer knows nothing about
# menus, and the menu owns no GPU state (it only appends to the caller's
# command list). That split is what lets the same menu run in-process, inside
# a .prx, or over someone else's frame later on.
add_library(rsx2d_quickmenu STATIC quickmenu.c)

target_include_directories(rsx2d_quickmenu
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(rsx2d_quickmenu PUBLIC rsx2d rt)

# The baked font is a generated artifact but is committed and lives inside the
# renderer's src (ps3_rsx2d_ui.c uses it); only the menu header is installed.
set(rsx2d_quickmenu_HEADERS
  quickmenu.h)
