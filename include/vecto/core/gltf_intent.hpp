#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/ray_visibility_intent.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
namespace vecto::core {
// Source indices refer to ImageIntent::digest, never display names. A missing
// index after explicit reload is diagnosed, never silently rebound or clamped.
struct GltfLightIntent final {
  bool enabled{};
  std::int64_t type{}; // directional, point, spot
  Color color{1,.9,.75,1};
  double intensity{80000},x{3},y{4},z{3},yaw{-125},pitch{-55};
  double range{20},inner_cone{20},outer_cone{40};
  friend bool operator==(const GltfLightIntent&,const GltfLightIntent&)=default;
};
struct GltfReferenceIntent final {
  std::int64_t scene{},clip{},imported_camera{-1}; // -1 clip = base pose; -1 camera = native
  std::string native_camera; // explicit native Camera UUID; empty = default reference view
  // Seconds. Speed is percent, integrated over document time from timeline_offset.
  // Source offset is an explicit starting position relative to trim start: reverse
  // hold playback starts at trim end when source_offset equals trim length.
  double trim_start{},trim_end{1000000},timeline_offset{},speed{100},source_offset{},source_time{};
  bool remap{},loop{};
  std::int64_t display{}; // shaded, unlit, wireframe
  bool maps{true},shadows{true},ground{true};
  // Inside a 3D Layer (gaussian-splats.md 7, GS-007): off, Gaussian Splat shadows and the raster
  // preview's mesh shadows leave the reference's meshes unshaded (the path tracer still shadows
  // them physically). Not used by the reference preview, whose Shadows switch it is not.
  bool receive_shadows{true};
  // Inside a 3D Layer: which rays see the reference's meshes (ray_visibility_intent.hpp).
  RayVisibilityIntent visibility;
  double shadow_softness{1},ground_size{8},ground_height{};
  Color ground_color{.25,.28,.3,1};
  std::array<GltfLightIntent,3> lights{{
      {true,0,{1,.9,.75,1},80000,3,4,3,-125,-55,20,20,40},
      {false,1,{.35,.55,1,1},20000,3,4,3,-125,-55,20,20,40},
      {false,2,{1,1,1,1},20000,3,4,3,-125,-55,20,20,40}}};
  friend bool operator==(const GltfReferenceIntent&,const GltfReferenceIntent&)=default;
};
struct GltfNumberSpec final {
  std::string id,label;
  double& (*member)(GltfReferenceIntent&) noexcept;
  const double& (*read)(const GltfReferenceIntent&) noexcept;
  double minimum,maximum,step;
};
struct GltfBoolSpec final {
  std::string id,label;
  bool& (*member)(GltfReferenceIntent&) noexcept;
  const bool& (*read)(const GltfReferenceIntent&) noexcept;
};
struct GltfIntegerSpec final {
  std::string id,label;
  std::int64_t& (*member)(GltfReferenceIntent&) noexcept;
  const std::int64_t& (*read)(const GltfReferenceIntent&) noexcept;
  std::int64_t minimum,maximum;
  std::array<std::string_view,3> choices{}; // empty for revision-bound source indices
};
struct GltfColorSpec final {
  std::string id,label;
  Color& (*member)(GltfReferenceIntent&) noexcept;
  const Color& (*read)(const GltfReferenceIntent&) noexcept;
};
[[nodiscard]] std::span<const GltfNumberSpec> gltf_number_specs();
[[nodiscard]] std::span<const GltfBoolSpec> gltf_bool_specs();
[[nodiscard]] std::span<const GltfIntegerSpec> gltf_integer_specs();
[[nodiscard]] std::span<const GltfColorSpec> gltf_color_specs();
[[nodiscard]] bool valid_gltf_intent(const GltfReferenceIntent&) noexcept;
}
