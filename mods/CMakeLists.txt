cmake_minimum_required(VERSION 3.21)

project(tc_mods LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32 AND NOT APPLE AND NOT UNIX)
  message(FATAL_ERROR "mods only supports Windows (MinGW-w64), macOS, and Linux; got ${CMAKE_SYSTEM_NAME}.")
endif()

get_filename_component(SIMPLEXC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(SIMPLEXC_DIR "${SIMPLEXC_ROOT}/compiler")
set(SIMPLEXC_BUILD "${SIMPLEXC_ROOT}/build/out")
set(MODS_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}")

if(CMAKE_BINARY_DIR STREQUAL "${SIMPLEXC_BUILD}")
  message(FATAL_ERROR "Binary directory must not be ${SIMPLEXC_BUILD}; use build/<preset>.")
endif()

function(mods_link_static target)
  if(WIN32)
    target_link_options(${target} PRIVATE -static)
  endif()
endfunction()

if(WIN32)
  set(MODS_LOADER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/mods_loader_win.cc")
else()
  set(MODS_LOADER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/mods_loader_mac.cc")
endif()

add_library(mods_engine STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/mods_engine.cc"
  ${MODS_LOADER_SOURCE})
target_include_directories(mods_engine PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${SIMPLEXC_ROOT}/base/config")
target_compile_options(mods_engine PRIVATE -O2 -Wall -Werror -fvisibility=hidden)
if(WIN32)
  target_compile_options(mods_engine PRIVATE -D__USE_MINGW_ANSI_STDIO=1)
endif()
set_target_properties(mods_engine PROPERTIES
  FOLDER "mods"
  POSITION_INDEPENDENT_CODE ON)

add_subdirectory(ffff0000-ffff0020-semihost)
add_subdirectory(ffff0020-ffff0060-mmiort)
add_subdirectory(ffff0060-ffff00a0-gfx)
