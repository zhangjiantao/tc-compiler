# LLVM::LLVM - static LLVM tree (C API only).
# Search: -DLLVM_ROOT, $TC_LLVM_DIR, <repo>/llvm-project-*/{install,build}-static.
# Candidate needs lib/cmake/llvm/LLVMConfig.cmake and lib/libLLVMCore.a.

if(NOT LLVM_ROOT AND DEFINED ENV{TC_LLVM_DIR} AND NOT "$ENV{TC_LLVM_DIR}" STREQUAL "")
  set(LLVM_ROOT "$ENV{TC_LLVM_DIR}")
endif()
if(NOT LLVM_ROOT)
  foreach(_llvm_pattern "install-static" "build-static")
    file(GLOB _llvm_candidates "${CMAKE_CURRENT_LIST_DIR}/../llvm-project-*/${_llvm_pattern}")
    foreach(_llvm_candidate ${_llvm_candidates})
      if(EXISTS "${_llvm_candidate}/lib/cmake/llvm/LLVMConfig.cmake" AND
         EXISTS "${_llvm_candidate}/lib/libLLVMCore.a")
        set(LLVM_ROOT "${_llvm_candidate}")
        break()
      endif()
    endforeach()
    if(LLVM_ROOT)
      break()
    endif()
  endforeach()
endif()

set(_llvm_shared OFF)
if(NOT LLVM_ROOT OR NOT EXISTS "${LLVM_ROOT}/lib/cmake/llvm/LLVMConfig.cmake" OR
   NOT EXISTS "${LLVM_ROOT}/lib/libLLVMCore.a")
  if(UNIX AND NOT APPLE)
    find_package(LLVM CONFIG QUIET)
    if(LLVM_FOUND)
      set(_llvm_shared ON)
    endif()
  endif()
endif()

if(NOT _llvm_shared)
  if(NOT LLVM_ROOT OR NOT EXISTS "${LLVM_ROOT}/lib/cmake/llvm/LLVMConfig.cmake" OR
     NOT EXISTS "${LLVM_ROOT}/lib/libLLVMCore.a")
    message(FATAL_ERROR
      "Static LLVM tree not found (need lib/cmake/llvm/LLVMConfig.cmake + lib/libLLVMCore.a).\n"
      "  Searched: -DLLVM_ROOT, $TC_LLVM_DIR, <repo>/llvm-project-*/{install,build}-static.\n"
      "  Build one from the repository root:\n"
      "    cmake -S llvm-project-<tag>/llvm -B llvm-project-<tag>/build-static -G Ninja \\\n"
      "      -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=\"$PWD/llvm-project-<tag>/install-static\" \\\n"
      "      -DBUILD_SHARED_LIBS=OFF -DLLVM_BUILD_LLVM_DYLIB=OFF -DLLVM_LINK_LLVM_DYLIB=OFF \\\n"
      "      -DLLVM_TARGETS_TO_BUILD=X86 -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_ENABLE_RTTI=OFF \\\n"
      "      -DLLVM_ENABLE_EH=OFF -DLLVM_BUILD_TOOLS=OFF -DLLVM_INCLUDE_TESTS=OFF\n"
      "      (macOS: use -DLLVM_TARGETS_TO_BUILD=AArch64 -DCMAKE_OSX_ARCHITECTURES=arm64)\n"
      "    cmake --install llvm-project-<tag>/build-static")
  endif()

  find_package(LLVM CONFIG REQUIRED
    PATHS "${LLVM_ROOT}/lib/cmake/llvm"
    NO_DEFAULT_PATH)
endif()

# LLVM_DEFINITIONS is a space-separated string in LLVMConfig.cmake, not a list.
separate_arguments(_llvm_defs NATIVE_COMMAND "${LLVM_DEFINITIONS}")

# C API components used by codegen; one backend per platform (llvm_ffi.cc).
if(_llvm_shared AND TARGET LLVM)
  set(_llvm_components LLVM)
elseif(APPLE)
  set(_llvm_components
    LLVMCore LLVMAnalysis LLVMPasses
    LLVMAArch64CodeGen LLVMAArch64AsmParser LLVMAArch64Desc
    LLVMAArch64Info LLVMAArch64Disassembler)
else()
  set(_llvm_components
    LLVMCore LLVMAnalysis LLVMPasses
    LLVMX86CodeGen LLVMX86AsmParser LLVMX86Desc
    LLVMX86Info LLVMX86Disassembler)
endif()

add_library(LLVM::LLVM INTERFACE IMPORTED)
# SYSTEM keeps third-party warnings out of -Werror; both properties are required.
set_target_properties(LLVM::LLVM PROPERTIES
  INTERFACE_INCLUDE_DIRECTORIES "${LLVM_INCLUDE_DIRS}"
  INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${LLVM_INCLUDE_DIRS}"
  INTERFACE_COMPILE_OPTIONS "${_llvm_defs}"
  INTERFACE_LINK_LIBRARIES "${_llvm_components}")

if(_llvm_shared)
  message(STATUS "LLVM: system shared (LLVM ${LLVM_PACKAGE_VERSION}, ${LLVM_INSTALL_PREFIX})")
else()
  message(STATUS "LLVM: static ${LLVM_ROOT} (LLVM ${LLVM_PACKAGE_VERSION}, ${LLVM_BUILD_TYPE})")
endif()
