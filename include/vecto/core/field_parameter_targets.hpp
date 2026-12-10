#pragma once

#include "vecto/core/document_properties.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace vecto::core {

// Parameters of a spatial Field that its own Field layers can drive at each sample, so a Field
// can sit inside another one. They are read where the Field is read, per point or per pixel.
//
// Only parameters that stay cheap per sample belong here. A parameter that shapes a blur or a
// solve would need a kernel or a re-solve per read, and Path Start, End and Offset would need a
// nearest-point search under a different trim per read.
enum class FieldParameterSlot : std::uint8_t {
  size_x, size_y, path_radius, path_inner_radius, noise_offset_x, noise_offset_y, point_radius,
  noise_scale_x, noise_scale_y, noise_rotation
};

struct FieldParameterSpec final {
  FieldParameterSlot slot{};
  std::string_view property, label;
  double low{}, high{};
  // Mask scales the authored value, which keeps it as the maximum. A parameter whose authored
  // value is usually zero, like an offset, starts as a Value layer: a Mask could not move it.
  bool starts_as_value{};
  // The To value such a Value layer starts with: one noise cell of Offset, a quarter turn.
  double value_high{1.0};
};

inline constexpr FieldParameterSpec kFieldWidth{FieldParameterSlot::size_x, kFieldSizeX, "Width", 1e-6, 1e6};
inline constexpr FieldParameterSpec kFieldDiameter{FieldParameterSlot::size_x, kFieldSizeX, "Diameter", 1e-6, 1e6};
inline constexpr FieldParameterSpec kFieldSizeXInput{FieldParameterSlot::size_x, kFieldSizeX, "Size X", 1e-6, 1e6};
inline constexpr FieldParameterSpec kFieldSizeYInput{FieldParameterSlot::size_y, kFieldSizeY, "Size Y", 1e-6, 1e6};
inline constexpr FieldParameterSpec kFieldPathRadiusInput{FieldParameterSlot::path_radius, kFieldPathRadius, "Radius", 1e-6, 1e6};
inline constexpr FieldParameterSpec kFieldPathInnerRadiusInput{FieldParameterSlot::path_inner_radius,
    "field.path_data.inner_radius", "Inner Radius", 0, 1e6};
inline constexpr FieldParameterSpec kFieldNoiseOffsetXInput{FieldParameterSlot::noise_offset_x,
    "scalar_noise.offset_x", "Offset X", -1e6, 1e6, true};
inline constexpr FieldParameterSpec kFieldNoiseOffsetYInput{FieldParameterSlot::noise_offset_y,
    "scalar_noise.offset_y", "Offset Y", -1e6, 1e6, true};
inline constexpr FieldParameterSpec kFieldNoiseScaleXInput{FieldParameterSlot::noise_scale_x,
    "scalar_noise.scale_x", "Scale X", 1, 10000};
inline constexpr FieldParameterSpec kFieldNoiseScaleYInput{FieldParameterSlot::noise_scale_y,
    "scalar_noise.scale_y", "Scale Y", 1, 10000};
inline constexpr FieldParameterSpec kFieldNoiseRotationInput{FieldParameterSlot::noise_rotation,
    "scalar_noise.rotation", "Rotation", -1e6, 1e6, true, 90.0};
inline constexpr FieldParameterSpec kFieldPointRadiusInput{FieldParameterSlot::point_radius,
    "field.point.radius", "Radius", 1e-6, 1e6};

// Whether this kind of Field has parameters its Field layers can drive, Time aside.
[[nodiscard]] constexpr bool field_accepts_parameter_inputs(FieldKind kind) noexcept {
  return kind == FieldKind::linear || kind == FieldKind::radial || kind == FieldKind::ellipse ||
      kind == FieldKind::rectangle || kind == FieldKind::path || kind == FieldKind::noise ||
      kind == FieldKind::point;
}

// What the inspector shows for this Field: Inner Radius exists only on Path curve data.
[[nodiscard]] inline std::span<const FieldParameterSpec> field_parameter_inputs(const FieldIntent& field) noexcept {
  static constexpr std::array linear{kFieldWidth};
  static constexpr std::array radial{kFieldDiameter};
  static constexpr std::array sized{kFieldSizeXInput, kFieldSizeYInput};
  static constexpr std::array influence{kFieldPathRadiusInput};
  static constexpr std::array curve_data{kFieldPathRadiusInput, kFieldPathInnerRadiusInput};
  static constexpr std::array noise{kFieldNoiseOffsetXInput, kFieldNoiseOffsetYInput, kFieldNoiseScaleXInput,
      kFieldNoiseScaleYInput, kFieldNoiseRotationInput};
  static constexpr std::array point{kFieldPointRadiusInput};
  switch (field.kind) {
    case FieldKind::linear: return linear;
    case FieldKind::radial: return radial;
    case FieldKind::ellipse: case FieldKind::rectangle: return sized;
    case FieldKind::path:
      if (field.path_data.output == PathFieldOutput::influence) return influence;
      return curve_data;
    case FieldKind::noise: return noise;
    case FieldKind::point: return point;
    default: return {};
  }
}

// Layer targets stay valid while the Field's Type is keyed to another kind.
[[nodiscard]] constexpr bool field_parameter_input_property(std::string_view property) noexcept {
  return property == kFieldSizeX || property == kFieldSizeY || property == kFieldPathRadius ||
      property == kFieldPathInnerRadiusInput.property || property == kFieldNoiseOffsetXInput.property ||
      property == kFieldNoiseOffsetYInput.property || property == kFieldNoiseScaleXInput.property ||
      property == kFieldNoiseScaleYInput.property || property == kFieldNoiseRotationInput.property ||
      property == "scalar_noise.offset" || property == "scalar_noise.scale" || property == kFieldPointRadiusInput.property;
}

// Whether a layer starts as a Value depends on the parameter it drives (FieldParameterSpec).
inline void apply_field_parameter_mode(const FieldIntent& field, FieldAssignment& layer) noexcept {
  for (const auto& spec : field_parameter_inputs(field))
    if (spec.starts_as_value && std::ranges::find(layer.target_properties, spec.property) != layer.target_properties.end()) {
      layer.mode = FieldLayerMode::value;
      layer.high = spec.value_high;
      return;
    }
}

// The GPU reads stacks nested this deep; deeper ones keep the CPU map rather than a huge shader.
inline constexpr std::size_t kMaximumGpuParameterDepth = 3;

[[nodiscard]] inline bool field_drives_parameter(const FieldIntent& field, std::string_view property) noexcept {
  return std::ranges::any_of(field.fields, [&](const FieldAssignment& layer) {
    return layer.enabled && field_assignment_affects(layer, property);
  });
}

// A new layer on this Field drives the first listed parameter unless the caller names others.
inline void start_field_parameter_layer(const FieldIntent& field, FieldAssignment& layer) {
  const auto inputs = field_parameter_inputs(field);
  if (!inputs.empty()) layer.target_properties = {std::string(inputs.front().property)};
  apply_field_parameter_mode(field, layer);
}

[[nodiscard]] inline double field_parameter_base(const FieldIntent& field, FieldParameterSlot slot) noexcept {
  switch (slot) {
    case FieldParameterSlot::size_x:
      return field.kind == FieldKind::radial ? std::max(field.size.x, field.size.y) : field.size.x;
    case FieldParameterSlot::size_y: return field.size.y;
    case FieldParameterSlot::path_radius: return field.path_radius;
    case FieldParameterSlot::path_inner_radius: return field.path_data.inner_radius;
    case FieldParameterSlot::noise_offset_x: return field.noise.offset_x;
    case FieldParameterSlot::noise_offset_y: return field.noise.offset_y;
    case FieldParameterSlot::point_radius: return field.population.radius;
    case FieldParameterSlot::noise_scale_x: return field.noise.scale_x;
    case FieldParameterSlot::noise_scale_y: return field.noise.scale_y;
    case FieldParameterSlot::noise_rotation: return field.noise.rotation;
  }
  return 0;
}

} // namespace vecto::core
