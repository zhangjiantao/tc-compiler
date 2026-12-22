include("${CMAKE_CURRENT_LIST_DIR}/mmiort.cmake")

set(MMIORT_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${MMIORT_GENERATED_DIR}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/tcm_mmio_rt.h.in"
               "${MMIORT_GENERATED_DIR}/tcm_mmio_rt.h" @ONLY)

set(MMIORT_MOD_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(MMIORT_LIBM_REF_DIR "${CMAKE_CURRENT_LIST_DIR}/libm_ref")

# File:symbol pairs; one source file may define several public symbols.
set(MMIORT_LIBM_REF_COPIES
    "s_floor.c:floor"           "sf_floor.c:floorf"
    "s_ceil.c:ceil"             "sf_ceil.c:ceilf"
    "s_trunc.c:trunc"           "sf_trunc.c:truncf"
    "s_round.c:round"           "sf_round.c:roundf"
    "s_rint.c:rint"             "sf_rint.c:rintf"
    "s_nearbyint.c:nearbyint"   "sf_nearbyint.c:nearbyintf"
    "s_cbrt.c:cbrt"             "sf_cbrt.c:cbrtf"
    "s_sin.c:sin"               "sf_sin.c:sinf"
    "s_cos.c:cos"               "sf_cos.c:cosf"
    "s_tan.c:tan"               "sf_tan.c:tanf"
    "s_asin.c:asin"             "sf_asin.c:asinf"
    "s_acos.c:acos"             "sf_acos.c:acosf"
    "s_atan.c:atan"             "sf_atan.c:atanf"
    "s_exp.c:exp"               "sf_exp.c:expf"
    "s_expm1.c:expm1"           "sf_expm1.c:expm1f"
    "s_log.c:log"               "sf_log.c:logf"
    "s_log10.c:log10"           "sf_log10.c:log10f"
    "s_log1p.c:log1p"           "sf_log1p.c:log1pf"
    "s_sinh.c:sinh"             "sf_sinh.c:sinhf"
    "s_cosh.c:cosh"             "sf_cosh.c:coshf"
    "s_tanh.c:tanh"             "sf_tanh.c:tanhf"
    "s_asinh.c:asinh"           "sf_asinh.c:asinhf"
    "s_acosh.c:acosh"           "sf_acosh.c:acoshf"
    "s_atanh.c:atanh"           "sf_atanh.c:atanhf"
    "s_erf.c:erf"               "s_erf.c:erfc"
    "sf_erf.c:erff"             "sf_erf.c:erfcf"
    "s_tgamma.c:tgamma"         "sf_tgamma.c:tgammaf"
    "s_j0.c:j0"                 "s_j0.c:y0"
    "sf_j0.c:j0f"               "sf_j0.c:y0f"
    "s_j1.c:j1"                 "s_j1.c:y1"
    "sf_j1.c:j1f"               "sf_j1.c:y1f"
    "s_jn.c:jn"                 "s_jn.c:yn"
    "sf_jn.c:jnf"               "sf_jn.c:ynf"
    "s_fmod.c:fmod"             "sf_fmod.c:fmodf"
    "s_remainder.c:remainder"   "sf_remainder.c:remainderf"
    "s_ilogb.c:ilogb"           "sf_ilogb.c:ilogbf"
    "s_logb.c:logb"             "sf_logb.c:logbf"
    "s_sincos.c:sincos"         "sf_sincos.c:sincosf"
    "s_pow.c:pow"               "sf_pow.c:powf"
    "s_hypot.c:hypot"           "sf_hypot.c:hypotf"
    "s_atan2.c:atan2"           "sf_atan2.c:atan2f"

    # Internal call-site renames: picolibc calls public symbols internally.
    "s_jn.c:j0"                 "s_jn.c:j1"
    "s_jn.c:y0"                 "s_jn.c:y1"
    "sf_jn.c:j0f"               "sf_jn.c:j1f"
    "sf_jn.c:y0f"               "sf_jn.c:y1f"
    "s_j0.c:sincos"             "s_j1.c:sincos"
    "sf_j0.c:sincosf"           "sf_j1.c:sincosf"
   )

# Fixed float flags for bit-exact picolibc results (-ffp-contract=off is crucial).
set(MMIORT_LIBM_REF_FLAGS
    -ffp-contract=off
    -fno-fast-math
    -fno-unsafe-math-optimizations
    -fno-finite-math-only
    -fno-reciprocal-math
    -frounding-math
    -fno-builtin
    -w)

function(mmiort_add_libm_ref target)
  set(_src_dir "${MMIORT_LIBM_REF_DIR}/picolibc/src")
  set(_srcs "")

  foreach(_entry IN LISTS MMIORT_LIBM_REF_COPIES)
    string(REPLACE ":" ";" _pair "${_entry}")
    list(GET _pair 0 _fname)
    list(GET _pair 1 _sym)
    set(_src "${_src_dir}/${_fname}")
    if (NOT EXISTS "${_src}")
      message(FATAL_ERROR "mmiort: missing libm_ref source ${_fname}")
    endif ()
    # One TU may be registered for several symbols; add the source once.
    if (NOT _src IN_LIST _srcs)
      list(APPEND _srcs "${_src}")
      set_property(SOURCE "${_src}" APPEND PROPERTY
                   COMPILE_DEFINITIONS TCRV_NO_LD_ALIAS)
    endif ()
    set_property(SOURCE "${_src}" APPEND PROPERTY
                 COMPILE_DEFINITIONS "${_sym}=tcm_ref_${_sym}")
  endforeach ()

  # Internal kernel and math_err helpers have no public symbol to rename.
  file(GLOB _noalias
       "${_src_dir}/k_*.c"
       "${_src_dir}/kf_*.c"
       "${_src_dir}/s_rem_pio2.c"
       "${_src_dir}/sf_rem_pio2.c"
       "${_src_dir}/sr_lgamma.c"
       "${_src_dir}/srf_lgamma.c"
       "${_src_dir}/math_err*.c")
  foreach(_src IN LISTS _noalias)
    if (NOT _src IN_LIST _srcs)
      list(APPEND _srcs "${_src}")
    endif ()
  endforeach ()

  list(APPEND _srcs
       "${MMIORT_LIBM_REF_DIR}/tcm_ref_sqrt.c"
       "${MMIORT_LIBM_REF_DIR}/tcm_ref_compat.c"
       "${MMIORT_MOD_DIR}/mmiort_host_shims.c")

  target_sources(${target} PRIVATE ${_srcs})

  # Source properties are directory-level; configure each shared source once.
  get_property(_configured DIRECTORY PROPERTY MMIORT_LIBM_REF_CONFIGURED)
  foreach(_src IN LISTS _srcs)
    if (_src IN_LIST _configured)
      continue()
    endif ()
    set_property(DIRECTORY APPEND PROPERTY MMIORT_LIBM_REF_CONFIGURED "${_src}")
    set_property(SOURCE "${_src}" APPEND PROPERTY
                 COMPILE_OPTIONS ${MMIORT_LIBM_REF_FLAGS})
    set_property(SOURCE "${_src}" APPEND PROPERTY INCLUDE_DIRECTORIES
                 "${MMIORT_LIBM_REF_DIR}/include")
    set_property(SOURCE "${_src}" APPEND PROPERTY
                 COMPILE_DEFINITIONS TCRV_NO_LD_ALIAS)
    if (CMAKE_C_COMPILER_ID STREQUAL "GNU")
      set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_OPTIONS -fsignaling-nans)
    endif ()
    if (CMAKE_SIZEOF_VOID_P EQUAL 4 AND (CMAKE_SYSTEM_PROCESSOR MATCHES "i[3-6]86|x86"))
      set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_OPTIONS -msse2 -mfpmath=sse)
    endif ()
  endforeach ()
endfunction()

add_library(mods_mmiort MODULE
  "${CMAKE_CURRENT_LIST_DIR}/mmiort.c"
  "${CMAKE_CURRENT_LIST_DIR}/mmiort_mod.c")
target_include_directories(mods_mmiort PRIVATE
  "${MODS_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}"
  "${MMIORT_GENERATED_DIR}")
target_compile_options(mods_mmiort PRIVATE -O2 -Wall -Werror -fvisibility=hidden)
if(WIN32)
  target_compile_options(mods_mmiort PRIVATE -D__USE_MINGW_ANSI_STDIO=1)
endif()
mods_link_static(mods_mmiort)
set_source_files_properties(
  "${CMAKE_CURRENT_LIST_DIR}/mmiort.c"
  PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties(
  "${CMAKE_CURRENT_LIST_DIR}/mmiort_mod.c"
  PROPERTIES COMPILE_OPTIONS "-Wall;-Werror")
set_target_properties(mods_mmiort PROPERTIES
  PREFIX "" OUTPUT_NAME "mmiort" FOLDER "mods"
  LIBRARY_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}/mods/ffff0020-ffff0060-mmiort")
if(WIN32)
  set_target_properties(mods_mmiort PROPERTIES SUFFIX ".dll"
    RUNTIME_OUTPUT_DIRECTORY "${SIMPLEXC_BUILD}/mods/ffff0020-ffff0060-mmiort")
elseif(APPLE)
  set_target_properties(mods_mmiort PROPERTIES SUFFIX ".dylib")
else()
  set_target_properties(mods_mmiort PROPERTIES SUFFIX ".so")
endif()
mmiort_add_libm_ref(mods_mmiort)

add_executable(mmiort_libm_selftest EXCLUDE_FROM_ALL
  "${MODS_DIR}/mmiort_libm_selftest.c"
  "${CMAKE_CURRENT_LIST_DIR}/mmiort.c")
target_include_directories(mmiort_libm_selftest PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}"
  "${CMAKE_CURRENT_LIST_DIR}/libm_ref"
  "${MMIORT_GENERATED_DIR}")
mmiort_add_libm_ref(mmiort_libm_selftest)
set_source_files_properties(
  "${MODS_DIR}/mmiort_libm_selftest.c"
  PROPERTIES COMPILE_OPTIONS "-Wall;-Werror")
if(NOT WIN32)
  target_link_libraries(mmiort_libm_selftest PRIVATE m)
endif()
set_target_properties(mmiort_libm_selftest PROPERTIES FOLDER "mods/tests")
