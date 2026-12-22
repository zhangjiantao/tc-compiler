/* llvm_ffi.hh - thin C++ wrapper over LLVM-C.
 *
 * Only two things beyond the C API are provided: RAII (context / module / builder / target machine
 * must be released on exception paths) and the fixed lowering pipeline (default<O2> +
 * EmitToMemoryBuffer(ObjectFile)) so call sites do not repeat the frozen parameters.
 *
 * Linked statically from the in-repo LLVM tree, so no LLVM library ships at runtime.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/DebugInfo.h>
#include <llvm-c/Error.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>

#include <map>
#include <utility>

namespace simplexc {

/* Triple and DataLayout are frozen values: changing one changes the target ABI.
 *
 * The compiler emits objects for its own platform - Windows builds COFF, macOS builds Mach-O
 * arm64. There is no configurable or cross target. */
#if defined(__APPLE__)
inline constexpr const char *kTriple = "arm64-apple-macos";
inline constexpr const char *kDataLayout = "e-m:o-i64:64-i128:128-n32:64-S128";
#elif defined(__linux__)
inline constexpr const char *kTriple = "x86_64-pc-linux-gnu";
inline constexpr const char *kDataLayout =
    "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-"
    "f80:128-n8:16:32:64-S128";
#else
inline constexpr const char *kTriple = "x86_64-pc-windows-gnu";
inline constexpr const char *kDataLayout =
    "e-m:w-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-"
    "f80:128-n8:16:32:64-S128";
#endif

/* Relocation model differs per platform, for different reasons.
 *   Windows: PIC - the object is memcpy'd to an unknown base; under Static, LLVM emits
 *            `movq $imm32,[disp32]` for stores into internal globals, producing an ADDR32
 *            relocation to an internal symbol, which the assembler contract rejects.
 *   macOS:   Static - arm64 PIC lowers external data references to GOT_LOAD_*, and the bare image
 *            has no GOT; under Static all internal references are adrp/add (PC-relative). */
#if defined(__APPLE__)
inline constexpr LLVMRelocMode kRelocMode = LLVMRelocStatic;
#else
inline constexpr LLVMRelocMode kRelocMode = LLVMRelocPIC;
#endif

/* Native target initializers; repeated calls are harmless (LLVM registers once). */
void init_native_target();

class Context {
public:
  Context() : ctx_(LLVMContextCreate()) {}
  ~Context() { LLVMContextDispose(ctx_); }
  Context(const Context &) = delete;
  Context &operator=(const Context &) = delete;
  LLVMContextRef get() const { return ctx_; }

private:
  LLVMContextRef ctx_;
};

class Module {
public:
  Module(LLVMContextRef ctx, const char *name)
      : mod_(LLVMModuleCreateWithNameInContext(name, ctx)) {
    LLVMSetTarget(mod_, kTriple);
    LLVMSetDataLayout(mod_, kDataLayout);
  }
  ~Module() { LLVMDisposeModule(mod_); }
  Module(const Module &) = delete;
  Module &operator=(const Module &) = delete;
  LLVMModuleRef get() const { return mod_; }

private:
  LLVMModuleRef mod_;
};

/* Owns a char* returned by the C API (module text, target lookup error). */
class Message {
public:
  ~Message() { LLVMDisposeMessage(p_); }
  Message(const Message &) = delete;
  Message &operator=(const Message &) = delete;
  Message() = default;
  char **out() { return &p_; }
  std::string str() const {
    return p_ != nullptr ? std::string(p_) : std::string();
  }

private:
  char *p_ = nullptr;
};

/* Target machine: RelocMode and CodeModel=Small are frozen choices, not per-call-site parameters.
 * PIC is required because the object is memcpy'd to a JIT base unknown at compile time (see
 * kRelocMode). */
class TargetMachine {
public:
  /* Returns nullptr and fills `*err` on failure; never throws (this layer knows no error taxonomy). */
  static TargetMachine *create(const char *triple, std::string *err);
  /* Features overload (e.g. "+bmi,+bmi2" from host_features.hh). Use it only for the machine that
     emits the object: the IR pipeline must stay host-independent, otherwise the same `.si` would
     take different optimization paths on different machines. */
  static TargetMachine *create(const char *triple, const char *features,
                               std::string *err);
  ~TargetMachine() { LLVMDisposeTargetMachine(tm_); }
  TargetMachine(const TargetMachine &) = delete;
  TargetMachine &operator=(const TargetMachine &) = delete;
  LLVMTargetMachineRef get() const { return tm_; }

  bool run_default_o2(LLVMModuleRef m, std::string *err);
  /* Runs an arbitrary pass pipeline string. Used to run `always-inline` before the main pipeline:
     the allocas for state slots live in the `tc_main` frame and inner functions reference them,
     which is invalid IR until they are inlined. */
  bool run_pipeline(const char *pipeline, LLVMModuleRef m, std::string *err);
  /* `LLVMTargetMachineEmitToMemoryBuffer(..., LLVMObjectFile)` -> object bytes. */
  bool emit_object(LLVMModuleRef m, std::vector<uint8_t> *out,
                   std::string *err);

private:
  explicit TargetMachine(LLVMTargetMachineRef tm) : tm_(tm) {}
  LLVMTargetMachineRef tm_ = nullptr;
};

/* Debug info stops at the line table: one CU/DIFile, one basic type, one subroutine type, and a
 * line number per instruction. The backend emits `.debug_line` so machine-code ranges map back to
 * source lines.
 *
 * No `dbg.value` / `dbg.declare`: those spill values into SSA names and rewrite machine code, while
 * turning debug info on and off must leave `.text` byte-identical. So this class only has a
 * position API.
 *
 * Both module flags are required, or the backend silently drops all debug info:
 *   - `Debug Info Version=3` (a version mismatch makes the backend emit nothing);
 *   - `Dwarf Version=4` - the C API has no parameter for it and LLVM 23 defaults to DWARF 5. */
class DebugInfo {
public:
  /* Builds the DIBuilder, CU, DIFile, basic type and subroutine type, and sets both module flags.
     `file` is the source path recorded in `.debug_line`. */
  DebugInfo(LLVMContextRef ctx, LLVMModuleRef mod, const std::string &file);
  ~DebugInfo();
  DebugInfo(const DebugInfo &) = delete;
  DebugInfo &operator=(const DebugInfo &) = delete;

  /* Attaches a DISubprogram to a function and sets its position to the declaration line; the
     returned scope feeds `set_loc`. `decl_line < 1` is treated as 1 because the verifier rejects a
     subprogram with a zero position. */
  LLVMMetadataRef attach_subprogram(LLVMValueRef fn, const std::string &name,
                                    int decl_line);
  /* Sets the builder position to `line` in `scope`, caching the DebugLoc per (scope, line).
     `line < 1` or `scope == nullptr` clears the position (some instructions belong to no source
     line). */
  void set_loc(LLVMBuilderRef bd, LLVMMetadataRef scope, int line);
  /* `LLVMDIBuilderFinalize`: must run before verify / optimize / emit, otherwise subprogram and
     scope closing info is not computed yet. Idempotent. */
  void finalize();

private:
  LLVMContextRef ctx_;
  LLVMDIBuilderRef db_ = nullptr;
  LLVMMetadataRef file_ = nullptr;
  LLVMMetadataRef sub_ty_ = nullptr;
  std::map<std::pair<LLVMMetadataRef, int>, LLVMMetadataRef> locs_;
  bool finalized_ = false;
};

inline std::string error_message(LLVMErrorRef e) {
  char *s = LLVMGetErrorMessage(e);
  std::string out = s != nullptr ? std::string(s) : std::string("?");
  LLVMDisposeErrorMessage(s);
  return out;
}

/* IR text of the module (same C API as the prototype `ir_text()`). */
std::string print_module(LLVMModuleRef m);
/* `LLVMVerifyModule(..., LLVMReturnStatusAction)`; fills `*err` on failure. */
bool verify_module(LLVMModuleRef m, std::string *err);

} // namespace simplexc
