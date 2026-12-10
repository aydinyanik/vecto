#pragma once

#include "vecto/core/material.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vecto::core {

enum class PathLengthMaterialKind : std::uint8_t { path_length, unknown };
enum class PathGradientMode : std::uint8_t { linear, along_curve, index, radial, conic, diamond, noise };

[[nodiscard]] std::string_view path_gradient_mode_name(PathGradientMode mode) noexcept;
[[nodiscard]] std::optional<PathGradientMode> parse_path_gradient_mode(std::string_view name) noexcept;
[[nodiscard]] FillMaterialType path_gradient_material_type(PathGradientMode mode) noexcept;

// Slice 009 authoritative Stroke material intent. It deliberately reuses Slice
// 007's stable GradientStop and linear-premultiplied color contract while keeping
// path-coordinate tables, flattened points, and renderer resources disposable.
struct PathLengthMaterialIntent final {
  PathLengthMaterialKind kind{PathLengthMaterialKind::path_length};
  std::string type_discriminator{"path_length"};
  std::uint32_t schema_version{1};
  std::vector<GradientStop> stops;
  std::optional<SampledGradientIntent> sampling;
  // Stroke gradients share one ramp. Coordinate modes use the shared materials;
  // Along Curve maps it through evaluated per-contour arc length; Index samples
  // one color for each whole generated member, regardless of contour count.
  PathGradientMode mode{PathGradientMode::along_curve};
  MappingSpace mapping_space{MappingSpace::object_bounds};
  AffineTransform mapping_transform{1.0, 0.0, 0.0, 1.0, 0.0, -0.5};
  ScalarNoiseSettings noise;
  GradientExtendMode extend{GradientExtendMode::pad};
  BlendColorSpace interpolation{BlendColorSpace::oklch};  // CPANEL-004
  bool longest_hue_route{};
  bool reverse{};
  // The shared ramp window (GradientRampWindow) and Index member spacing.
  double ramp_offset{};
  double ramp_scale{1.0};
  double ramp_pivot{};
  IndexGradientSpacing index_spacing{IndexGradientSpacing::ends};
  // Unknown variants preserve their payload byte-for-byte and evaluate as
  // transparent. Known path_length materials keep this empty.
  std::string opaque_payload;
  bool enabled{true}; // disabling retains the authored ramp and its animation
  friend bool operator==(const PathLengthMaterialIntent&,
                         const PathLengthMaterialIntent&) = default;
};

[[nodiscard]] GradientRampWindow gradient_ramp_window(const PathLengthMaterialIntent& material) noexcept;

[[nodiscard]] bool valid_path_length_material(
    const PathLengthMaterialIntent& value) noexcept;

// Disposable paint intent for the shared coordinate-material renderer.
[[nodiscard]] FillMaterialIntent path_gradient_paint(const PathLengthMaterialIntent& value);

}  // namespace vecto::core
