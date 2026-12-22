cmake_minimum_required(VERSION 3.21)

project(simplexc LANGUAGES C CXX)
if(WIN32 OR UNIX)
  enable_language(ASM)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SIMPLEXC_COMMON_COMPILE_OPTIONS -O2 -Wall -Werror)
if(WIN32)
  # msvcrt printf needs the ANSI stdio path for %zu / %llu.
  list(APPEND SIMPLEXC_COMMON_COMPILE_OPTIONS -D__USE_MINGW_ANSI_STDIO=1)
endif()

add_library(simplexc_flags INTERFACE)
target_compile_options(simplexc_flags INTERFACE ${SIMPLEXC_COMMON_COMPILE_OPTIONS})

# Extra warnings for tool selftests.
set(SIMPLEXC_STRICT_COMPILE_OPTIONS -Wextra -Wpedantic)
add_library(simplexc_strict_flags INTERFACE)
target_compile_options(simplexc_strict_flags INTERFACE ${SIMPLEXC_STRICT_COMPILE_OPTIONS})
target_link_libraries(simplexc_strict_flags INTERFACE simplexc_flags)

get_filename_component(SIMPLEXC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(SIMPLEXC_DIR "${SIMPLEXC_ROOT}/compiler")
target_include_directories(simplexc_flags INTERFACE "${SIMPLEXC_DIR}")

# Outputs go to build/out.
set(SIMPLEXC_BUILD "${SIMPLEXC_ROOT}/build/out")
if(CMAKE_BINARY_DIR STREQUAL "${SIMPLEXC_BUILD}"
   OR CMAKE_BINARY_DIR STREQUAL "${SIMPLEXC_DIR}/build")
  message(FATAL_ERROR "Binary directory cannot be ${SIMPLEXC_BUILD}: it holds build outputs and baselines.\n"
    "  Use build/<preset> (`cmake --preset mingw` / `cmake --preset mac`).")
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../cmake")
find_package(LLVM REQUIRED)

function(simplexc_link_static target)
  if(WIN32)
    target_link_options(${target} PRIVATE -static)
  endif()
endfunction()

function(simplexc_set_target_folder target folder)
  if(TARGET ${target})
    set_target_properties(${target} PROPERTIES FOLDER "${folder}")
  endif()
endfunction()

include("${CMAKE_CURRENT_SOURCE_DIR}/core_sources.cmake")

if(WIN32)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(SIMPLEXC_OBJ "${CMAKE_BINARY_DIR}/objs")

# Manually built COFF objects, embedded into the DLL.
set(SIMPLEXC_OBJ_COMMON_FLAGS
  "-std=c++${CMAKE_CXX_STANDARD}" ${SIMPLEXC_COMMON_COMPILE_OPTIONS}
  -I "${SIMPLEXC_DIR}")
function(simplexc_add_object name source)
  if(source MATCHES "\\.S$")
    set(_flags)
  else()
    set(_flags ${SIMPLEXC_OBJ_COMMON_FLAGS})
  endif()
  add_custom_command(
    OUTPUT "${SIMPLEXC_OBJ}/${name}.o"
    COMMAND ${CMAKE_CXX_COMPILER} ${_flags} -c "${SIMPLEXC_ROOT}/${source}"
            -o "${SIMPLEXC_OBJ}/${name}.o"
    DEPENDS "${SIMPLEXC_ROOT}/${source}"
    COMMENT "Compiling ${source} -> build/<preset>/objs/${name}.o"
    VERBATIM)
  set(SIMPLEXC_OBJ_OUTPUTS "${SIMPLEXC_OBJ_OUTPUTS}" "${SIMPLEXC_OBJ}/${name}.o" PARENT_SCOPE)
endfunction()

set(SIMPLEXC_OBJ_OUTPUTS "")
# Do not add -fno-exceptions: existing objects use GCC defaults.
simplexc_add_object(coff       compiler/assemble/coff.cc)
simplexc_add_object(entry_shim shell/entry_shim_win.S)
simplexc_add_object(rt_min     compiler/runtime/rt_min_win.cc)

add_custom_target(objs ALL DEPENDS ${SIMPLEXC_OBJ_OUTPUTS})

set_source_files_properties("${SIMPLEXC_OBJ}/coff.o"
  PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)

set(SIMPLEXC_EMBEDDED_WIN_OBJS "${CMAKE_BINARY_DIR}/shell/embedded_objs_win.cc")
add_custom_command(
  OUTPUT "${SIMPLEXC_EMBEDDED_WIN_OBJS}"
  COMMAND ${Python3_EXECUTABLE} "${SIMPLEXC_ROOT}/tools/compiler/gen_embedded_objs.py"
          --objs-dir "${SIMPLEXC_OBJ}" --out "${SIMPLEXC_EMBEDDED_WIN_OBJS}"
  DEPENDS "${SIMPLEXC_OBJ}/entry_shim.o" "${SIMPLEXC_OBJ}/rt_min.o"
          "${SIMPLEXC_ROOT}/tools/compiler/gen_embedded_objs.py"
  COMMENT "Generating shell/embedded_objs_win.cc"
  VERBATIM)

set(SIMPLEXC_EMBEDDED_PREFIX "${CMAKE_BINARY_DIR}/shell/embedded_prefix.cc")
add_custom_command(
  OUTPUT "${SIMPLEXC_EMBEDDED_PREFIX}"
  COMMAND ${Python3_EXECUTABLE} "${SIMPLEXC_ROOT}/tools/compiler/gen_embedded_prefix.py"
          --src "${SIMPLEXC_ROOT}/shell/stdlib/stdlib_prefix_win.si"
          --out "${SIMPLEXC_EMBEDDED_PREFIX}"
  DEPENDS "${SIMPLEXC_ROOT}/shell/stdlib/stdlib_prefix_win.si"
          "${SIMPLEXC_ROOT}/tools/compiler/gen_embedded_prefix.py"
  COMMENT "Generating shell/embedded_prefix.cc"
  VERBATIM)

# core_selftest: end-to-end compile self-test (not in the DLL).
add_executable(core_selftest
  "${SIMPLEXC_ROOT}/compiler/test/core_selftest.cc"
  "${SIMPLEXC_ROOT}/base/config/config.cc"
  ${SIMPLEXC_CORE_BOUNDARY_SOURCES}
  ${SIMPLEXC_CORE_SOURCES}
  "${SIMPLEXC_EMBEDDED_PREFIX}"
  "${SIMPLEXC_EMBEDDED_WIN_OBJS}"
  ${SIMPLEXC_EXTERN_RESOLVER_SOURCES}
  "${SIMPLEXC_OBJ}/coff.o")
set_target_properties(core_selftest PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_include_directories(core_selftest PRIVATE "${SIMPLEXC_DIR}" "${SIMPLEXC_ROOT}"
  "${SIMPLEXC_ROOT}/base/config")
target_link_libraries(core_selftest PRIVATE simplexc_flags LLVM::LLVM mods_engine)

endif() # WIN32

# hir_selftest: sema self-test (no frontend, no LLVM).
add_executable(hir_selftest
  "${SIMPLEXC_ROOT}/compiler/sema/test/hir_selftest.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/test/hir_dump.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/types.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/const_eval.cc")
target_include_directories(hir_selftest PRIVATE "${SIMPLEXC_DIR}/sema")
simplexc_link_static(hir_selftest)
target_link_libraries(hir_selftest PRIVATE simplexc_flags)

# analyze_selftest: source -> AST -> sema dump + invariants (no LLVM).
add_executable(analyze_selftest
  "${SIMPLEXC_ROOT}/compiler/sema/test/analyze_selftest.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/analyze.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/layout.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/test/hir_dump.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/hir_source.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/types.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/const_eval.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/decls.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/lexer.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/parser.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/frontend.cc")
target_include_directories(analyze_selftest PRIVATE "${SIMPLEXC_DIR}/sema")
simplexc_link_static(analyze_selftest)
target_link_libraries(analyze_selftest PRIVATE simplexc_flags)

# pass_selftest: HIR pass pipeline self-test.
add_executable(pass_selftest ${SIMPLEXC_PASS_SELFTEST_SOURCES})
target_include_directories(pass_selftest PRIVATE
  "${SIMPLEXC_DIR}" "${SIMPLEXC_ROOT}/base/config")
simplexc_link_static(pass_selftest)
target_link_libraries(pass_selftest PRIVATE simplexc_flags)

# codegen_selftest: source -> IR keys (links LLVM, no object output).
add_executable(codegen_selftest
  "${SIMPLEXC_ROOT}/compiler/codegen/test/codegen_selftest.cc"
  "${SIMPLEXC_ROOT}/base/config/config.cc"
  ${SIMPLEXC_CORE_SOURCES})
target_include_directories(codegen_selftest PRIVATE
  "${SIMPLEXC_DIR}" "${SIMPLEXC_ROOT}/base/config")
simplexc_link_static(codegen_selftest)
target_link_libraries(codegen_selftest PRIVATE simplexc_flags LLVM::LLVM)

# field_dispatch_selftest: hand-built IR for the field dispatch pass.
add_executable(field_dispatch_selftest
  "${SIMPLEXC_ROOT}/compiler/codegen/test/field_dispatch_selftest.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/passes/field_dispatch.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/llvm_ffi.cc")
target_include_directories(field_dispatch_selftest PRIVATE "${SIMPLEXC_DIR}")
simplexc_link_static(field_dispatch_selftest)
target_link_libraries(field_dispatch_selftest PRIVATE simplexc_flags LLVM::LLVM)
add_custom_command(TARGET field_dispatch_selftest POST_BUILD
  COMMAND "$<TARGET_FILE:field_dispatch_selftest>"
  WORKING_DIRECTORY "${SIMPLEXC_ROOT}"
  COMMENT "Running field_dispatch_selftest"
  VERBATIM)

if(WIN32)
# asm_x64_selftest: x86_64 assembler block encoder (no frontend, no LLVM).
add_executable(asm_x64_selftest
  "${SIMPLEXC_ROOT}/compiler/codegen/asm_x64.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/test/asm_x64_selftest.cc")
set_target_properties(asm_x64_selftest PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_link_options(asm_x64_selftest PRIVATE -static)
target_link_libraries(asm_x64_selftest PRIVATE simplexc_strict_flags)
add_custom_command(TARGET asm_x64_selftest POST_BUILD
  COMMAND "$<TARGET_FILE:asm_x64_selftest>"
  WORKING_DIRECTORY "${SIMPLEXC_ROOT}"
  COMMENT "Running asm_x64_selftest"
  VERBATIM)
endif()

if(APPLE)
  set(SIMPLEXC_OBJ_MAC "${CMAKE_BINARY_DIR}/objs_mac")

  add_custom_command(
    OUTPUT "${SIMPLEXC_OBJ_MAC}/rt_min_mac.o"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SIMPLEXC_OBJ_MAC}"
    COMMAND ${CMAKE_CXX_COMPILER} -std=c++23 -O2 -Wall
            -c "${SIMPLEXC_DIR}/runtime/rt_min_mac.cc"
            -o "${SIMPLEXC_OBJ_MAC}/rt_min_mac.o"
    DEPENDS "${SIMPLEXC_DIR}/runtime/rt_min_mac.cc"
    COMMENT "Compiling runtime/rt_min_mac.cc -> build/<preset>/objs_mac/rt_min_mac.o"
    VERBATIM)

  add_custom_command(
    OUTPUT "${SIMPLEXC_OBJ_MAC}/entry_shim_mac.o"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SIMPLEXC_OBJ_MAC}"
    COMMAND ${CMAKE_C_COMPILER} -c "${SIMPLEXC_ROOT}/shell/entry_shim_mac.S"
            -o "${SIMPLEXC_OBJ_MAC}/entry_shim_mac.o"
    DEPENDS "${SIMPLEXC_ROOT}/shell/entry_shim_mac.S"
    COMMENT "Assembling shell/entry_shim_mac.S -> build/<preset>/objs_mac/entry_shim_mac.o"
    VERBATIM)

  add_custom_command(
    OUTPUT "${SIMPLEXC_OBJ_MAC}/rt_syscall_mac.o"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SIMPLEXC_OBJ_MAC}"
    COMMAND ${CMAKE_C_COMPILER} -c "${SIMPLEXC_DIR}/runtime/rt_syscall_mac.S"
            -o "${SIMPLEXC_OBJ_MAC}/rt_syscall_mac.o"
    DEPENDS "${SIMPLEXC_DIR}/runtime/rt_syscall_mac.S"
    COMMENT "Assembling runtime/rt_syscall_mac.S -> build/<preset>/objs_mac/rt_syscall_mac.o"
    VERBATIM)

  add_custom_target(simplexc_mac_objs ALL
    DEPENDS "${SIMPLEXC_OBJ_MAC}/rt_min_mac.o"
            "${SIMPLEXC_OBJ_MAC}/entry_shim_mac.o"
            "${SIMPLEXC_OBJ_MAC}/rt_syscall_mac.o")
elseif(UNIX)
  set(SIMPLEXC_OBJ_LINUX "${CMAKE_BINARY_DIR}/objs_linux")

  add_custom_command(
    OUTPUT "${SIMPLEXC_OBJ_LINUX}/rt_min_linux.o"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SIMPLEXC_OBJ_LINUX}"
    COMMAND ${CMAKE_CXX_COMPILER} -std=c++23 -O2 -Wall -fPIC -fno-stack-protector
            -c "${SIMPLEXC_DIR}/runtime/rt_min_linux.cc"
            -o "${SIMPLEXC_OBJ_LINUX}/rt_min_linux.o"
    DEPENDS "${SIMPLEXC_DIR}/runtime/rt_min_linux.cc"
    COMMENT "Compiling runtime/rt_min_linux.cc -> build/<preset>/objs_linux/rt_min_linux.o"
    VERBATIM)

  add_custom_command(
    OUTPUT "${SIMPLEXC_OBJ_LINUX}/entry_shim_linux.o"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SIMPLEXC_OBJ_LINUX}"
    COMMAND ${CMAKE_C_COMPILER} -fPIC -c "${SIMPLEXC_ROOT}/shell/entry_shim_linux.S"
            -o "${SIMPLEXC_OBJ_LINUX}/entry_shim_linux.o"
    DEPENDS "${SIMPLEXC_ROOT}/shell/entry_shim_linux.S"
    COMMENT "Assembling shell/entry_shim_linux.S -> build/<preset>/objs_linux/entry_shim_linux.o"
    VERBATIM)

  add_custom_target(simplexc_linux_objs ALL
    DEPENDS "${SIMPLEXC_OBJ_LINUX}/rt_min_linux.o"
            "${SIMPLEXC_OBJ_LINUX}/entry_shim_linux.o")
endif() # APPLE / UNIX

add_subdirectory(tools)

# Copy compile_commands.json for clangd next to the sources.
add_custom_target(compile_commands ALL
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_BINARY_DIR}/compile_commands.json"
          "${CMAKE_CURRENT_SOURCE_DIR}/compile_commands.json"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_BINARY_DIR}/compile_commands.json"
          "${SIMPLEXC_ROOT}/compile_commands.json"
  COMMENT "Updating compile_commands.json in compiler/ and repo root (for clangd)"
  VERBATIM)

simplexc_set_target_folder(objs "compiler/runtime")
simplexc_set_target_folder(simplexc_mac_objs "compiler/runtime")
simplexc_set_target_folder(core_selftest "compiler/tests")
simplexc_set_target_folder(hir_selftest "compiler/tests")
simplexc_set_target_folder(analyze_selftest "compiler/tests")
simplexc_set_target_folder(pass_selftest "compiler/tests")
simplexc_set_target_folder(codegen_selftest "compiler/tests")
simplexc_set_target_folder(asm_x64_selftest "compiler/tests")
simplexc_set_target_folder(compile_commands "compiler/build")
