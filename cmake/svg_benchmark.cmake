# Explicit opt-in target: never built by ALL or registered with CTest.
if(BUILD_TESTING AND TARGET vecto_svg AND TARGET vecto_product_presenter AND TARGET vecto_image_io)
  add_executable(vecto-svg-benchmark EXCLUDE_FROM_ALL
    benchmarks/svg/svg_benchmark.cpp)
  target_link_libraries(vecto-svg-benchmark PRIVATE vecto_product_presenter vecto_skia_renderer)
  target_include_directories(vecto-svg-benchmark PRIVATE include src "${VECTO_SKIA_ROOT}")
  target_compile_features(vecto-svg-benchmark PRIVATE cxx_std_20)
  target_compile_definitions(vecto-svg-benchmark PRIVATE
    ${VECTO_SKIA_PLATFORM_DEFINITIONS} VECTO_PRODUCT_SCENE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(vecto-svg-benchmark PRIVATE
    vecto_svg vecto::color vecto::application vecto::qt_boundary vecto_skia_binary
    Qt6::Core Qt6::Gui Qt6::Widgets ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES})
  if(MSVC)
    target_compile_options(vecto-svg-benchmark PRIVATE /EHsc)
    target_compile_definitions(vecto-svg-benchmark PRIVATE _ITERATOR_DEBUG_LEVEL=0)
    set_property(TARGET vecto-svg-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
    target_link_libraries(vecto-svg-benchmark PRIVATE Psapi)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The presenter's shared canvas context lives on the process Vulkan device.
    target_link_libraries(vecto-svg-benchmark PRIVATE
      vecto_linux_output_context X11::X11 PkgConfig::VECTO_FONTCONFIG ${CMAKE_DL_LIBS})
    set_property(TARGET vecto-svg-benchmark PROPERTY BUILD_RPATH
      "${VECTO_QT_ROOT}/lib;${VECTO_OCIO_ROOT}/lib;${VECTO_OIIO_ROOT}/lib")
  endif()
  vecto_deploy_image_io(vecto-svg-benchmark)
  file(TO_CMAKE_PATH "${VECTO_QT_ROOT}" svg_benchmark_qt_root)
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/svg-benchmark-runtime-$<CONFIG>.json"
    CONTENT "{\"executable\":\"$<TARGET_FILE:vecto-svg-benchmark>\",\"qt_root\":\"${svg_benchmark_qt_root}\"}\n")
endif()
