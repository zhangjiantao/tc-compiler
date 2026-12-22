/* elf.hh - ELF64 x86_64 relocatable objects -> blob that the game can JIT
 * (shared types in common.hh).
 *
 * Accepts LLVM LLVMObjectFile output plus runtime/shim objects built by g++/clang++
 * on Linux x86_64. Output Blob = 8-byte header + machine code; entry_off is relative
 * to the machine code, header word = out_len | (1<<62) (bit62: the game does not free
 * the pointer).
 */
#pragma once

#include <string_view>
#include <vector>

#include "assemble/common.hh"
#include "assemble/extern_resolver.hh"

namespace tc {

AsmResult assemble_elf(const std::vector<ObjectFile> &objs,
                       std::string_view entry_symbol, ExternResolver &resolver,
                       const AsmOptions &opt = {});

} // namespace tc
