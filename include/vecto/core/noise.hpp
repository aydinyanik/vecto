#pragma once

#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {

inline constexpr double kScalarNoiseMaxFrequency = 10000.0;

// Canonical scalar-noise intent shared by materials, fields, effectors, and
// other procedural consumers. Consumers supply explicit local/world coordinates
// and bounds; mapping selects the domain before the signal is evaluated.
enum class ScalarNoiseFamily : std::uint8_t {
  smooth_fbm, perlin, simplex, gabor, turbulence, ridged, curl_flow, cellular,
  phasor, white, box, sparse, ripple, scratches, paper, stone, wave
};
enum class ScalarNoiseMapping : std::uint8_t { object_space, canvas, object_bounds };
inline constexpr double kScalarNoiseObjectUnit = 100.0;
enum class ScalarNoiseCellularOutput : std::uint8_t {
  f1, f2, f2_minus_f1, smooth_f1, cell_value, distance_to_edge, n_sphere_radius
};
enum class ScalarNoiseCellularMetric : std::uint8_t {
  euclidean, manhattan, chebyshev, minkowski
};

struct SplineProfilePoint final {
  Uuid id;
  double position{};
  double value{};
  Point in_handle{};
  Point out_handle{};
  // Editing constraint only; evaluation and animation use the handle coordinates.
  bool tangents_linked{true};
  friend bool operator==(const SplineProfilePoint&, const SplineProfilePoint&) = default;
};

struct ScalarNoiseSettings final {
#define NOISE_SIGNAL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) TYPE MEMBER{DEFAULT};
#include "noise_signal_fields.inc"
#undef NOISE_SIGNAL_FIELD
  ScalarNoiseMapping mapping{ScalarNoiseMapping::object_space};
  // Empty is an identity remap. Stable point IDs are required when authored.
  std::vector<SplineProfilePoint> remap;
  // Inside a Pattern, whole cycles per tile and wrapped lattice cells make the
  // noise repeat seamlessly (scalar_noise_tiling). Ignored outside a Pattern.
  bool seamless{true};
  friend bool operator==(const ScalarNoiseSettings&, const ScalarNoiseSettings&) = default;
};

// Transient per-field edit; omitted values and the authored remap are preserved.
struct ScalarNoiseProperties final {
#define NOISE_SIGNAL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) std::optional<TYPE> MEMBER{};
#include "noise_signal_fields.inc"
#undef NOISE_SIGNAL_FIELD
  std::optional<ScalarNoiseMapping> mapping{};
  std::optional<bool> seamless{};

  std::optional<std::vector<SplineProfilePoint>> remap{};
  // Transient whole-curve/reset intent; ordinary mixed edits preserve coordinates
  // unchanged on the primary profile. This is never serialized or animated.
  bool remap_replace_values{};

  void apply(ScalarNoiseSettings& value) const {
#define NOISE_FIELD(MEMBER,LOW,HIGH) if (MEMBER) value.MEMBER = *MEMBER;
#include "noise_animation_fields.inc"
#undef NOISE_FIELD
    if (remap) value.remap = *remap;
  }
  friend bool operator==(const ScalarNoiseProperties&, const ScalarNoiseProperties&) = default;
};

// Where a mapped domain point lands on the noise lattice. The domain turns by Rotation
// (degrees, clockwise on the Y-down canvas), stretches by Scale X/Y along the turned axes,
// then takes Frequency and Offset. Every term can vary per sample (Field-driven controls).
struct ScalarNoiseDomain final {
  double frequency{3.0};
  double offset_x{};
  double offset_y{};
  double scale_x{100.0};  // percent
  double scale_y{100.0};
  double rotation{};
};
[[nodiscard]] inline ScalarNoiseDomain scalar_noise_domain(const ScalarNoiseSettings& noise) noexcept {
  return {noise.frequency, noise.offset_x, noise.offset_y, noise.scale_x, noise.scale_y, noise.rotation};
}
// The linear part (Rotation and Scale X/Y, without Frequency) as {a, b, c, d}: x' = a x + c y,
// y' = b x + d y. Identity at the defaults.
[[nodiscard]] std::array<double, 4> scalar_noise_shape(const ScalarNoiseDomain& domain) noexcept;
[[nodiscard]] Point scalar_noise_lattice_point(const ScalarNoiseDomain& domain, Point mapped) noexcept;

// The linear two-point remap (-1 to 1) a new noise owner starts with.
[[nodiscard]] std::vector<SplineProfilePoint> default_noise_remap();
[[nodiscard]] std::string_view scalar_noise_mapping_name(ScalarNoiseMapping) noexcept;
[[nodiscard]] std::optional<ScalarNoiseMapping> parse_scalar_noise_mapping(std::string_view) noexcept;
// Maps owner-local document coordinates to the shared, Y-up noise domain.
[[nodiscard]] AffineTransform scalar_noise_mapping_transform(
    ScalarNoiseMapping mapping, Rect bounds, AffineTransform local_to_canvas = {}) noexcept;
// Immutable, CPU/GPU-shared toroidal void-and-cluster threshold asset.
inline constexpr int kScalarBlueNoiseSide = 64;
[[nodiscard]] const std::array<std::uint8_t, kScalarBlueNoiseSide*kScalarBlueNoiseSide>& scalar_blue_noise_tile();

[[nodiscard]] std::string_view scalar_noise_family_name(ScalarNoiseFamily value) noexcept;
[[nodiscard]] std::optional<ScalarNoiseFamily> parse_scalar_noise_family(std::string_view value) noexcept;
[[nodiscard]] std::string_view scalar_noise_cellular_output_name(ScalarNoiseCellularOutput value) noexcept;
[[nodiscard]] std::optional<ScalarNoiseCellularOutput> parse_scalar_noise_cellular_output(std::string_view value) noexcept;
[[nodiscard]] std::string_view scalar_noise_cellular_metric_name(ScalarNoiseCellularMetric value) noexcept;
[[nodiscard]] std::optional<ScalarNoiseCellularMetric> parse_scalar_noise_cellular_metric(std::string_view value) noexcept;
[[nodiscard]] bool valid_scalar_noise_settings(const ScalarNoiseSettings& value) noexcept;

}  // namespace vecto::core
