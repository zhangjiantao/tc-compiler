cmake_minimum_required(VERSION 3.21)
project(tc-compiler LANGUAGES NONE)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

if(APPLE OR WIN32 OR UNIX)
  add_subdirectory(mods)
  add_subdirectory(compiler)
  add_subdirectory(hook)
else()
  message(FATAL_ERROR
    "Only Windows (MinGW-w64), macOS, and Linux are supported; got ${CMAKE_SYSTEM_NAME}. "
    )
endif()
