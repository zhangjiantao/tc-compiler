include("${CMAKE_CURRENT_LIST_DIR}/gfx.cmake")

set(TCRV_VERSION_MAJOR 2)
set(TCRV_VERSION_MINOR 1)
set(TCRV_VERSION_PATCH 3)
set(TCRV_VERSION_STRING "2.1.3")

set(GFX_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated/gfx")
file(MAKE_DIRECTORY "${GFX_GENERATED_DIR}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/tcm_gfx.h.in"
               "${GFX_GENERATED_DIR}/tcm_gfx.h" @ONLY)

add_library(mods_gfx MODULE
  "${CMAKE_CURRENT_LIST_DIR}/gfx_mod.cc"
  "${CMAKE_CURRENT_LIST_DIR}/gfx.c"
  "${CMAKE_CURRENT_LIST_DIR}/gfx_mmio.c"
  "${CMAKE_CURRENT_LIST_DIR}/gfx_platform.c")
target_include_directories(mods_gfx PRIVATE
  "${MODS_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}"
  "${GFX_GENERATED_DIR}")
target_compile_options(mods_gfx PRIVATE -O2 -Wall -Werror -fvisibility=hidden)
if(WIN32)
  target_compile_options(mods_gfx PRIVATE -D__USE_MINGW_ANSI_STDIO=1)
endif()
mods_link_static(mods_gfx)
set_source_files_properties(
  "${CMAKE_CURRENT_LIST_DIR}/gfx.c"
  "${CMAKE_CURRENT_LIST_DIR}/gfx_mmio.c"
  "${CMAKE_CURRENT_LIST_DIR}/gfx_platform.c"
  PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(
  "${CMAKE_CURRENT_LIST_DIR}/gfx_mod.cc"
  PROPERTIES COMPILE_OPTIONS "-Wall;-Werror")
set_target_properties(mods_gfx PROPERTIES
  PREFIX "" OUTPUT_NAME "gfx" FOLDER "mods"
  LIBRARY_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}/mods/ffff0060-ffff00a0-gfx")
if(WIN32)
  set_target_properties(mods_gfx PROPERTIES SUFFIX ".dll"
    RUNTIME_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}/mods/ffff0060-ffff00a0-gfx")
elseif(APPLE)
  set_target_properties(mods_gfx PROPERTIES SUFFIX ".dylib")
else()
  set_target_properties(mods_gfx PROPERTIES SUFFIX ".so")
endif()
