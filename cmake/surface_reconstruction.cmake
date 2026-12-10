# Surface reconstruction (Point Cloud > Mesh; gaussian-splats.md section 12): screened Poisson
# reconstruction on the pinned PoissonRecon headers (dependencies.lock.json, poisson_recon).
# Configuring never downloads; without the verified SDK lane Mesh stays visibly unavailable.
if(WIN32)
  set(_surface_platform msvc-x64)
else()
  set(_surface_platform linux-x64)
endif()
set(VECTO_POISSON_ROOT "$ENV{VECTO_SDK_CACHE}/installed/poisson/poisson-18.76-${_surface_platform}-headers"
  CACHE PATH "Verified optional Poisson surface reconstruction SDK")

set(_surface_sdk OFF)
if(EXISTS "${VECTO_POISSON_ROOT}/vecto-poisson-sdk.json")
  find_program(_surface_python NAMES python3 python REQUIRED)
  execute_process(COMMAND "${_surface_python}" "${CMAKE_SOURCE_DIR}/tools/setup_poisson.py"
    --quick-check --prefix "${VECTO_POISSON_ROOT}" RESULT_VARIABLE _surface_check OUTPUT_QUIET ERROR_QUIET)
  if(NOT _surface_check EQUAL 0)
    message(FATAL_ERROR "Poisson SDK failed provenance verification; run tools/setup_poisson.py --check")
  endif()
  set(_surface_sdk ON)
else()
  message(STATUS "Point Cloud > Mesh unavailable: provision tools/setup_poisson.py --build")
endif()

if(_surface_sdk)
  add_library(vecto_surface_reconstruction STATIC src/surface/poisson_surface.cpp)
else()
  add_library(vecto_surface_reconstruction STATIC src/surface/surface_unavailable.cpp)
endif()
target_include_directories(vecto_surface_reconstruction PUBLIC include)
target_link_libraries(vecto_surface_reconstruction PUBLIC vecto_model)
target_compile_features(vecto_surface_reconstruction PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(vecto_surface_reconstruction PRIVATE /W4 /permissive- /EHsc /bigobj)
  set_property(TARGET vecto_surface_reconstruction PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_surface_reconstruction PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(_surface_sdk)
  target_include_directories(vecto_surface_reconstruction SYSTEM PRIVATE "${VECTO_POISSON_ROOT}/include/PoissonRecon")
  if(MSVC)
    # The library's templates use std::is_pod, which the Microsoft standard library reports as
    # deprecated in C++20 even through system headers. This is that library's own switch for
    # code that cannot be changed; it applies to the one adapter source only.
    target_compile_definitions(vecto_surface_reconstruction PRIVATE _SILENCE_CXX20_IS_POD_DEPRECATION_WARNING)
  endif()
  if(TARGET Vecto)
    add_custom_command(TARGET Vecto POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${VECTO_POISSON_ROOT}/licenses" "$<TARGET_FILE_DIR:Vecto>/licenses/surface-reconstruction")
  endif()
  install(DIRECTORY "${VECTO_POISSON_ROOT}/licenses/" DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/licenses/surface-reconstruction")
endif()

# Point Cloud > Mesh runs the reconstruction from an editor job.
target_link_libraries(vecto_application PRIVATE vecto_surface_reconstruction)
