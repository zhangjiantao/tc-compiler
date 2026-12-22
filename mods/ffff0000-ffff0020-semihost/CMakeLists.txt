include("${CMAKE_CURRENT_LIST_DIR}/semihost.cmake")

set(SEMIHOST_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${SEMIHOST_GENERATED_DIR}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/tcm_semihost.h.in"
               "${SEMIHOST_GENERATED_DIR}/tcm_semihost.h" @ONLY)

add_library(mods_semihost MODULE
  "${CMAKE_CURRENT_LIST_DIR}/semihost.cc"
  "${CMAKE_CURRENT_LIST_DIR}/network.cc"
  "${CMAKE_CURRENT_LIST_DIR}/audio.cc"
  "${CMAKE_CURRENT_LIST_DIR}/miniaudio_impl.cc")
target_include_directories(mods_semihost PRIVATE
  "${MODS_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}"
  "${SEMIHOST_GENERATED_DIR}")
target_compile_options(mods_semihost PRIVATE -O2 -Wall -Werror -fvisibility=hidden)
if(WIN32)
  target_compile_options(mods_semihost PRIVATE -D__USE_MINGW_ANSI_STDIO=1)
  target_link_libraries(mods_semihost PRIVATE ws2_32)
endif()
mods_link_static(mods_semihost)
set_source_files_properties(
  "${CMAKE_CURRENT_LIST_DIR}/miniaudio_impl.cc"
  PROPERTIES COMPILE_OPTIONS "-w")
set_target_properties(mods_semihost PROPERTIES
  PREFIX "" OUTPUT_NAME "semihost" FOLDER "mods"
  LIBRARY_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}/mods/ffff0000-ffff0020-semihost")
if(WIN32)
  set_target_properties(mods_semihost PROPERTIES SUFFIX ".dll"
    RUNTIME_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}/mods/ffff0000-ffff0020-semihost")
elseif(APPLE)
  set_target_properties(mods_semihost PROPERTIES SUFFIX ".dylib")
else()
  set_target_properties(mods_semihost PROPERTIES SUFFIX ".so")
  target_link_libraries(mods_semihost PRIVATE dl pthread m)
endif()
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/assets")
  add_custom_target(mod_semihost_assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_LIST_DIR}/assets"
            "${SIMPLEXC_BUILD}/mods/ffff0000-ffff0020-semihost/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_LIST_DIR}/ffff0000-ffff0020-semihost.txt"
            "${SIMPLEXC_BUILD}/mods/ffff0000-ffff0020-semihost/ffff0000-ffff0020-semihost.txt")
  set_target_properties(mod_semihost_assets PROPERTIES FOLDER "mods")
  add_dependencies(mods_semihost mod_semihost_assets)
endif()

add_executable(net_selftest EXCLUDE_FROM_ALL
  "${MODS_DIR}/net_selftest.cc"
  "${SIMPLEXC_ROOT}/base/config/config.cc")
target_include_directories(net_selftest PRIVATE
  "${MODS_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}"
  "${SEMIHOST_GENERATED_DIR}"
  "${SIMPLEXC_ROOT}/base/config")
target_compile_options(net_selftest PRIVATE -O2 -Wall -Werror -fvisibility=hidden)
if(WIN32)
  target_compile_options(net_selftest PRIVATE -D__USE_MINGW_ANSI_STDIO=1)
  target_link_libraries(net_selftest PRIVATE ws2_32)
endif()
mods_link_static(net_selftest)
set_target_properties(net_selftest PROPERTIES FOLDER "mods/tests")
add_dependencies(net_selftest mods_semihost)
