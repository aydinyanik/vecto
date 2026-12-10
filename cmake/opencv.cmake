include(GNUInstallDirs)
# Optional adapter: configuring never downloads and does not require this SDK.
option(VECTO_ENABLE_MOTION_ANALYSIS "Enable optional OpenCV motion analysis" ON)
if(NOT VECTO_ENABLE_MOTION_ANALYSIS OR (NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  return()
endif()
if(WIN32)
  set(_mt_platform msvc-x64)
else()
  set(_mt_platform linux-x64)
endif()
set(VECTO_OPENCV_ROOT "$ENV{VECTO_SDK_CACHE}/installed/opencv/opencv-4.12.0-${_mt_platform}-static-release"
  CACHE PATH "Verified optional OpenCV SDK")
if(NOT EXISTS "${VECTO_OPENCV_ROOT}/vecto-opencv-sdk.json")
  message(STATUS "Motion analysis unavailable: provision tools/setup_opencv.py --build; tracker commands remain disabled")
  return()
endif()
find_program(_mt_python NAMES python3 python REQUIRED)
execute_process(COMMAND "${_mt_python}" "${CMAKE_SOURCE_DIR}/tools/setup_opencv.py"
  --quick-check --prefix "${VECTO_OPENCV_ROOT}" RESULT_VARIABLE _mt_check OUTPUT_QUIET ERROR_QUIET)
if(NOT _mt_check EQUAL 0)
  message(FATAL_ERROR "OpenCV SDK failed provenance verification; run tools/setup_opencv.py --check")
endif()
find_package(OpenCV 4.12.0 EXACT CONFIG REQUIRED COMPONENTS core imgproc video features2d calib3d flann
  # Windows: the static build's own config, not the top-level "Windows pack" one,
  # whose runtime table does not know MSVC 14.5x (Visual Studio 2026).
  PATHS "${VECTO_OPENCV_ROOT}/staticlib" "${VECTO_OPENCV_ROOT}" "${VECTO_OPENCV_ROOT}/lib/cmake/opencv4" NO_DEFAULT_PATH)
add_library(vecto_motion_analysis STATIC src/motion_analysis/opencv_analyzer.cpp src/motion_analysis/opencv_patch.cpp
  src/motion_analysis/opencv_reacquire.cpp src/motion_analysis/opencv_optical_flow.cpp src/motion_analysis/opencv_planar.cpp
  src/motion_analysis/opencv_lens.cpp src/motion_analysis/opencv_masked.cpp src/motion_analysis/opencv_features.cpp)
target_include_directories(vecto_motion_analysis PUBLIC include)
target_compile_features(vecto_motion_analysis PUBLIC cxx_std_20)
target_link_libraries(vecto_motion_analysis PUBLIC vecto::application PRIVATE ${OpenCV_LIBS})
if(MSVC)
  target_compile_options(vecto_motion_analysis PRIVATE /EHsc /W4)
  set_property(TARGET vecto_motion_analysis PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_motion_analysis PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(TARGET vecto_desktop_widgets)
  target_compile_definitions(vecto_desktop_widgets PRIVATE VECTO_MOTION_ANALYSIS)
  target_link_libraries(vecto_desktop_widgets PRIVATE vecto_motion_analysis)
endif()
if(TARGET Vecto)
  target_link_libraries(Vecto PRIVATE vecto_motion_analysis)
  add_custom_command(TARGET Vecto POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${VECTO_OPENCV_ROOT}/licenses" "$<TARGET_FILE_DIR:Vecto>/licenses/motion-analysis")
endif()
# Both platforms retain notices in installed distributions, in addition to build-tree deployment.
install(DIRECTORY "${VECTO_OPENCV_ROOT}/licenses/" DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/licenses/motion-analysis")
include("${CMAKE_CURRENT_LIST_DIR}/ceres.cmake")
