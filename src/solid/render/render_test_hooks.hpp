#pragma once
#include "scene.hpp"

namespace vecto::solid {
struct Scene;
struct RayCamera;
namespace test {
struct SourceMappingProbe { ShadingMaterial material; Vec3 normal; float coverage{},position_u{},position_v{}; SurfaceMap mapping; float filtered_red{}; };
// Exercises the shared CPU/CUDA sampling bodies without exposing OpenPBR's defining header to tests.
SourceMappingProbe probe_source_mapping(const Scene&,const RayCamera&,Hit,float footprint=0);
struct ReceiverClassificationProbe {
  bool camera_holdout{},camera_ao{},physical_artwork{},receiver_start{};
  bool baseline_filter{},baseline_resume{};
  bool physical_queries{true},first_vertex_ao{true},complete{};
};
// Synthetic crossings for the catcher test's canvas scene: mesh 0, receiver
// instance 0, ordinary instance 1 and artwork instance/material 3. The copy becomes
// opaque mid-probe; baseline AO crosses the ordinary object before a retained catcher.
// Defined in embree.cpp so tests do not include OpenPBR's defining header.
ReceiverClassificationProbe probe_receiver_classification(Scene scene);
} // namespace test
} // namespace vecto::solid
