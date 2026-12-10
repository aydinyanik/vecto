# vecto_runtime_rig: rig and constraint math shared by Vecto's constraint pass and the game
# runtime's constraint program (GAME-020, docs/plans/game-character-runtime.md section 4.5).
# No dependencies; nothing here includes a Vecto header. runtime/core adds this directory.
#
# Standalone it builds with the runtime's rules: C++20, no exceptions, no RTTI, warnings as
# errors, floating-point contraction off and no fast-math. Inside Vecto it takes vecto_model's
# warning, runtime-library and floating-point settings, so Vecto's constraint results stay
# bit for bit what they were before the math moved here (tests/constraint_math_dump.cpp).
# Vecto's clang-cl build contracts a * b + c into fused multiply-adds; the standalone runtime
# does not, so the two differ by the rounding of those operations (see the GAME-020 report).
cmake_minimum_required(VERSION 3.21)

add_library(vecto_runtime_rig STATIC src/rig_math.cpp)
target_sources(vecto_runtime_rig PRIVATE src/secondary_math.cpp)  # GAME-021
target_include_directories(vecto_runtime_rig PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(vecto_runtime_rig PUBLIC cxx_std_20)
set_target_properties(vecto_runtime_rig PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON
                                                   COMPILE_WARNING_AS_ERROR ON)

if(TARGET vecto_model)
  if(MSVC)
    target_compile_options(vecto_runtime_rig PRIVATE /W4 /permissive- /EHsc)
    target_compile_definitions(vecto_runtime_rig PUBLIC _ITERATOR_DEBUG_LEVEL=0)
    set_property(TARGET vecto_runtime_rig PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  else()
    target_compile_options(vecto_runtime_rig PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  target_link_libraries(vecto_model PUBLIC vecto_runtime_rig)
  return()
endif()

if(COMMAND vecto_runtime_compile_options)
  vecto_runtime_compile_options(vecto_runtime_rig NO_EXCEPTIONS)
endif()
