set(SIMPLEXC_FRONTEND_SOURCES
  "${SIMPLEXC_ROOT}/compiler/frontend/decls.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/lexer.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/parser.cc"
  "${SIMPLEXC_ROOT}/compiler/frontend/frontend.cc"
)

set(SIMPLEXC_CODEGEN_SOURCES
  "${SIMPLEXC_ROOT}/compiler/codegen/module_build.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/codegen.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/asm_x64.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/llvm_ffi.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/host_features.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/passes/field_dispatch.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/passes/ir_dump.cc"
  "${SIMPLEXC_ROOT}/compiler/codegen/passes/pass_manager.cc"
)

set(SIMPLEXC_SEMA_SOURCES
  "${SIMPLEXC_ROOT}/compiler/sema/analyze.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/layout.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/types.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/const_eval.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/hir_source.cc"
)

set(SIMPLEXC_OPT_SOURCES
  "${SIMPLEXC_ROOT}/compiler/opt/pass_manager.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/lazy_code_motion.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/cond_expand.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/cond_fold.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/cond_merge.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/state_var.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/dump_source.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/cast_fold.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/cond_store_or.cc"
  "${SIMPLEXC_ROOT}/compiler/opt/hot_cycle.cc"
)

set(SIMPLEXC_CORE_SOURCES
  ${SIMPLEXC_FRONTEND_SOURCES}
  ${SIMPLEXC_CODEGEN_SOURCES}
  ${SIMPLEXC_SEMA_SOURCES}
  ${SIMPLEXC_OPT_SOURCES}
)

set(SIMPLEXC_PASS_SELFTEST_SOURCES
  "${SIMPLEXC_ROOT}/compiler/opt/test/pass_selftest.cc"
  ${SIMPLEXC_OPT_SOURCES}
  "${SIMPLEXC_ROOT}/base/config/config.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/test/hir_dump.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/hir_source.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/types.cc"
  "${SIMPLEXC_ROOT}/compiler/sema/const_eval.cc"
)

# External symbol resolver: core + platform impl.
if(WIN32)
  set(SIMPLEXC_EXTERN_RESOLVER_SOURCES
    "${SIMPLEXC_ROOT}/compiler/assemble/extern_resolver.cc"
    "${SIMPLEXC_ROOT}/compiler/assemble/extern_resolver_win.cc")
elseif(APPLE)
  set(SIMPLEXC_EXTERN_RESOLVER_SOURCES
    "${SIMPLEXC_ROOT}/compiler/assemble/extern_resolver.cc"
    "${SIMPLEXC_ROOT}/compiler/assemble/extern_resolver_mac.cc")
else()
  set(SIMPLEXC_EXTERN_RESOLVER_SOURCES
    "${SIMPLEXC_ROOT}/compiler/assemble/extern_resolver.cc"
    "${SIMPLEXC_ROOT}/compiler/assemble/extern_resolver_linux.cc")
endif()

# Core boundary: pipeline + platform impl.
if(WIN32)
  set(SIMPLEXC_CORE_BOUNDARY_SOURCES
    "${SIMPLEXC_ROOT}/compiler/pipeline.cc"
    "${SIMPLEXC_ROOT}/compiler/simplexc_core_win.cc")
elseif(APPLE)
  set(SIMPLEXC_CORE_BOUNDARY_SOURCES
    "${SIMPLEXC_ROOT}/compiler/pipeline.cc"
    "${SIMPLEXC_ROOT}/compiler/simplexc_core_mac.cc")
else()
  set(SIMPLEXC_CORE_BOUNDARY_SOURCES
    "${SIMPLEXC_ROOT}/compiler/pipeline.cc"
    "${SIMPLEXC_ROOT}/compiler/simplexc_core_linux.cc")
endif()
