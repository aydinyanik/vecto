# Windows clang-cl lanes only (windows-clang-*): compiler runtime, CPU baseline and
# opt-in profile-guided optimization. The MSVC lane and Linux never include these flags.
if(NOT (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
  return()
endif()

# clang-cl's __builtin_cpu_supports reads __cpu_model from compiler-rt's builtins,
# which lld-link does not add by itself.
get_filename_component(_vecto_llvm_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
string(REGEX MATCH "^[0-9]+" _vecto_clang_major "${CMAKE_CXX_COMPILER_VERSION}")
set(_vecto_clang_runtime_dir "${_vecto_llvm_bin}/../lib/clang/${_vecto_clang_major}/lib/windows")
set(_vecto_clang_builtins "${_vecto_clang_runtime_dir}/clang_rt.builtins-x86_64.lib")
if(NOT EXISTS "${_vecto_clang_builtins}")
  message(FATAL_ERROR "clang-cl builtins library not found: ${_vecto_clang_builtins}")
endif()
link_libraries("${_vecto_clang_builtins}")

# CPU baseline. x86-64-v3 (AVX2, FMA, BMI1/2, F16C, MOVBE) covers Intel and AMD processors
# from 2015 onward; AVX-512 stays a runtime choice because most consumer CPUs lack it.
# The clang-cl Skia variant (tools/setup_skia_windows.py) is built for the same baseline.
set(VECTO_CPU_BASELINE "x86-64-v3" CACHE STRING
  "clang-cl -march for every C/C++ target (empty = compiler default, SSE2)")
if(VECTO_CPU_BASELINE)
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/clang:-march=${VECTO_CPU_BASELINE}>")
endif()

# Shipped executables refuse to start on an older CPU with a message instead of crashing
# on an illegal instruction. The check itself is compiled for plain x86-64.
function(vecto_add_cpu_baseline_check)
  if(NOT VECTO_CPU_BASELINE)
    return()
  endif()
  set(_source "${CMAKE_SOURCE_DIR}/src/ui/windows/cpu_baseline_check.cpp")
  set_source_files_properties("${_source}" DIRECTORY "${CMAKE_SOURCE_DIR}" PROPERTIES
    COMPILE_OPTIONS "/clang:-march=x86-64"
    SKIP_PRECOMPILE_HEADERS ON)
  foreach(_target IN ITEMS Vecto vecto-cli)
    if(TARGET ${_target})
      target_sources(${_target} PRIVATE "${_source}")
    endif()
  endforeach()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL vecto_add_cpu_baseline_check)

# Profile-guided optimization (SETUP_ENV.md, tools/windows_clang_pgo.py). Off by default:
# VECTO_PGO_GENERATE builds instrumented binaries that write .profraw files when run;
# VECTO_PGO_USE optimizes with a merged .profdata from such a run.
option(VECTO_PGO_GENERATE "Build clang-cl binaries instrumented for profile collection" OFF)
set(VECTO_PGO_USE "" CACHE FILEPATH "Merged clang .profdata to optimize with (empty = no PGO)")
if(VECTO_PGO_GENERATE AND VECTO_PGO_USE)
  message(FATAL_ERROR "VECTO_PGO_GENERATE and VECTO_PGO_USE are mutually exclusive")
endif()
if(VECTO_PGO_GENERATE)
  set(_vecto_clang_profile "${_vecto_clang_runtime_dir}/clang_rt.profile-x86_64.lib")
  if(NOT EXISTS "${_vecto_clang_profile}")
    message(FATAL_ERROR "clang-cl profile runtime not found: ${_vecto_clang_profile}")
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-instr-generate>")
  link_libraries("${_vecto_clang_profile}")
elseif(VECTO_PGO_USE)
  if(NOT EXISTS "${VECTO_PGO_USE}")
    message(FATAL_ERROR "VECTO_PGO_USE profile not found: ${VECTO_PGO_USE}")
  endif()
  file(TO_CMAKE_PATH "${VECTO_PGO_USE}" _vecto_pgo_profile)
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-instr-use=${_vecto_pgo_profile}>")
  # Owner-approved (2026-11-20): these report profile coverage, not code defects. Files the
  # training never ran have no data, and any source edit after training makes the profile
  # partly stale; both only cost optimization, so they must not fail warnings-as-errors.
  # Only PGO-use builds silence them; every other warning stays an error.
  add_compile_options(
    "$<$<COMPILE_LANGUAGE:C,CXX>:-Wno-profile-instr-unprofiled>"
    "$<$<COMPILE_LANGUAGE:C,CXX>:-Wno-profile-instr-missing>"
    "$<$<COMPILE_LANGUAGE:C,CXX>:-Wno-profile-instr-out-of-date>")
  # Recompile everything when the profile changes.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_vecto_pgo_profile}")
endif()
