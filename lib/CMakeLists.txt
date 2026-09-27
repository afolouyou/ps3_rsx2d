add_library(rsx2d STATIC src/ps3_rsx2d.c src/ps3_rsx2d_ui.c)
set_target_properties(rsx2d PROPERTIES OUTPUT_NAME ps3_rsx2d)

target_include_directories(rsx2d
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${PS3DEV}/ppu/include
    ${PS3DEV}/ppu/include/simdmath)

# The lib itself only needs libgcm_sys (mm/init), librsx (emitters) and the
# CRT.  Consumer link surface is kept minimal; the sample adds the rest.
target_link_libraries(rsx2d PUBLIC gcm_sys rsx sysutil)

# The Quick Menu UI layer now lives in exPS3 (ui/quick-menu) and is added from
# the top-level CMakeLists.txt as an external subdirectory.