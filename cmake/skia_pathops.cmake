# Skia PathOps for Vecto booleans: compiled from the pinned source, or taken from a
# PDF-enabled Skia library that already contains them (tools/setup_skia_linux.py).
if(VECTO_SKIA_READY)
  file(STRINGS "${VECTO_SKIA_ARGS_FILE}" _vecto_skia_pdf REGEX "^skia_enable_pdf *= *true")
endif()
if(VECTO_SKIA_READY AND _vecto_skia_pdf)
  # A PDF-enabled Skia library already contains PathOps (its PDF backend uses them).
  set(VECTO_BOOLEAN_GEOMETRY_SOURCE src/geometry/skia_boolean_adapter.cpp)
  add_library(vecto_skia_pathops INTERFACE)
  target_link_libraries(vecto_skia_pathops INTERFACE vecto_skia_binary)
elseif(VECTO_SKIA_READY)
  set(VECTO_BOOLEAN_GEOMETRY_SOURCE src/geometry/skia_boolean_adapter.cpp)
  set(_vecto_pathops_root "${VECTO_SKIA_ROOT}/src/pathops")
  add_library(vecto_skia_pathops STATIC
    "${_vecto_pathops_root}/SkAddIntersections.cpp"
    "${_vecto_pathops_root}/SkDConicLineIntersection.cpp"
    "${_vecto_pathops_root}/SkDCubicLineIntersection.cpp"
    "${_vecto_pathops_root}/SkDCubicToQuads.cpp"
    "${_vecto_pathops_root}/SkDLineIntersection.cpp"
    "${_vecto_pathops_root}/SkDQuadLineIntersection.cpp"
    "${_vecto_pathops_root}/SkIntersections.cpp"
    "${_vecto_pathops_root}/SkOpAngle.cpp"
    "${_vecto_pathops_root}/SkOpBuilder.cpp"
    "${_vecto_pathops_root}/SkOpCoincidence.cpp"
    "${_vecto_pathops_root}/SkOpContour.cpp"
    "${_vecto_pathops_root}/SkOpCubicHull.cpp"
    "${_vecto_pathops_root}/SkOpEdgeBuilder.cpp"
    "${_vecto_pathops_root}/SkOpSegment.cpp"
    "${_vecto_pathops_root}/SkOpSpan.cpp"
    "${_vecto_pathops_root}/SkPathOpsAsWinding.cpp"
    "${_vecto_pathops_root}/SkPathOpsCommon.cpp"
    "${_vecto_pathops_root}/SkPathOpsConic.cpp"
    "${_vecto_pathops_root}/SkPathOpsCubic.cpp"
    "${_vecto_pathops_root}/SkPathOpsCurve.cpp"
    "${_vecto_pathops_root}/SkPathOpsDebug.cpp"
    "${_vecto_pathops_root}/SkPathOpsLine.cpp"
    "${_vecto_pathops_root}/SkPathOpsOp.cpp"
    "${_vecto_pathops_root}/SkPathOpsQuad.cpp"
    "${_vecto_pathops_root}/SkPathOpsRect.cpp"
    "${_vecto_pathops_root}/SkPathOpsSimplify.cpp"
    "${_vecto_pathops_root}/SkPathOpsTSect.cpp"
    "${_vecto_pathops_root}/SkPathOpsTightBounds.cpp"
    "${_vecto_pathops_root}/SkPathOpsTypes.cpp"
    "${_vecto_pathops_root}/SkPathOpsWinding.cpp"
    "${_vecto_pathops_root}/SkPathWriter.cpp"
    "${_vecto_pathops_root}/SkReduceOrder.cpp")
  target_include_directories(vecto_skia_pathops SYSTEM PRIVATE "${VECTO_SKIA_ROOT}")
  target_compile_definitions(vecto_skia_pathops PRIVATE
    SKIA_IMPLEMENTATION=1 ${VECTO_SKIA_PLATFORM_DEFINITIONS})
  target_compile_features(vecto_skia_pathops PRIVATE cxx_std_20)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # PathOps exposes diagnostic dumps even with release headers. The minimal
    # Linux SDK omits this optional core source, so compile its matching version.
    target_sources(vecto_skia_pathops PRIVATE "${VECTO_SKIA_ROOT}/src/core/SkPathDump.cpp")
  endif()
  if(MSVC)
    target_compile_options(vecto_skia_pathops PRIVATE /EHsc /W0)
    set_property(TARGET vecto_skia_pathops PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()
else()
  set(VECTO_BOOLEAN_GEOMETRY_SOURCE src/geometry/fallback_boolean_adapter.cpp)
endif()
