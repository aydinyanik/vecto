# Optional camera solver (TRACK-003): Ceres Solver + Eigen inside the motion-analysis adapter.
# Configuring never downloads; without the verified SDKs Camera Track stays visibly unavailable.
if(NOT TARGET vecto_motion_analysis)
  return()
endif()
set(VECTO_CERES_ROOT "$ENV{VECTO_SDK_CACHE}/installed/ceres/ceres-2.2.0-${_mt_platform}-static-release"
  CACHE PATH "Verified optional Ceres SDK")
set(VECTO_EIGEN_ROOT "$ENV{VECTO_SDK_CACHE}/installed/eigen/eigen-3.4.0-${_mt_platform}-headers"
  CACHE PATH "Verified optional Eigen SDK")
if(NOT EXISTS "${VECTO_CERES_ROOT}/vecto-ceres-sdk.json" OR NOT EXISTS "${VECTO_EIGEN_ROOT}/vecto-eigen-sdk.json")
  message(STATUS "Camera solver unavailable: provision tools/setup_eigen.py --build and tools/setup_ceres.py --build")
  return()
endif()
execute_process(COMMAND "${_mt_python}" "${CMAKE_SOURCE_DIR}/tools/setup_ceres.py"
  --quick-check --prefix "${VECTO_CERES_ROOT}" RESULT_VARIABLE _ceres_check OUTPUT_QUIET ERROR_QUIET)
if(NOT _ceres_check EQUAL 0)
  message(FATAL_ERROR "Ceres/Eigen SDK failed provenance verification; run tools/setup_ceres.py --check")
endif()
find_package(Eigen3 3.4.0 EXACT CONFIG REQUIRED PATHS "${VECTO_EIGEN_ROOT}/share/eigen3/cmake" NO_DEFAULT_PATH)
find_package(Ceres 2.2.0 EXACT CONFIG REQUIRED PATHS "${VECTO_CERES_ROOT}/lib/cmake/Ceres" NO_DEFAULT_PATH)
set(_vecto_camera_solver_sources src/motion_analysis/camera_solver.cpp src/motion_analysis/camera_bundle.cpp
  src/motion_analysis/camera_solve_geometry.cpp src/motion_analysis/camera_solve_incremental.cpp src/motion_analysis/camera_solve_chunks.cpp
  src/motion_analysis/camera_solve_lens.cpp src/motion_analysis/camera_solve_model.cpp src/motion_analysis/camera_solve_rotation.cpp
  src/motion_analysis/camera_solve_refine.cpp src/motion_analysis/camera_solve_report.cpp src/motion_analysis/camera_solve_shutter.cpp
  # TRACK-004 T4b: target lens calibration (detection + the staged fit on the shared lens equation).
  src/motion_analysis/opencv_calibration_target.cpp src/motion_analysis/lens_calibration_fit.cpp src/motion_analysis/lens_calibrator_adapter.cpp)
target_sources(vecto_motion_analysis PRIVATE ${_vecto_camera_solver_sources})
# Everything that instantiates Eigen is compiled for the CPU baseline the Ceres SDK was built
# for (plain x86-64). Eigen's inline functions have the same names whatever the vector width,
# so the linker kept one copy of each: with these sources built for x86-64-v3 (windows-clang),
# Ceres ran AVX2 variants against buffers it had sized for SSE2 and corrupted the heap in its
# Schur eliminator (Camera Track on the city walk, 2026-11-22). The precompiled header is for
# the wider baseline, so these sources go without it.
function(vecto_use_ceres_cpu_baseline)
  if(VECTO_CPU_BASELINE)
    set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS "/clang:-march=x86-64"
      SKIP_PRECOMPILE_HEADERS ON)
  endif()
endfunction()
vecto_use_ceres_cpu_baseline(${_vecto_camera_solver_sources})
# Eigen code that is not MPL2 (none is used) fails to compile; Ceres/Eigen headers stay system headers.
target_compile_definitions(vecto_motion_analysis PRIVATE VECTO_CAMERA_SOLVER EIGEN_MPL2_ONLY MAX_LOG_LEVEL=-1)
target_link_libraries(vecto_motion_analysis PRIVATE Ceres::ceres Eigen3::Eigen)
if(TARGET Vecto)
  add_custom_command(TARGET Vecto POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${VECTO_CERES_ROOT}/licenses" "$<TARGET_FILE_DIR:Vecto>/licenses/camera-solver")
endif()
install(DIRECTORY "${VECTO_CERES_ROOT}/licenses/" DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/licenses/camera-solver")
