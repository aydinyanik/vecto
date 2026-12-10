#pragma once
#include "vecto/core/normal_map.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Curvature (FX > Texture) outputs how strongly the surface bends at each pixel
// (docs/features/texture-maps.md section 3). Height input derives the unit normal as
// Normal Map does, with Depth as Strength and Radius as its smoothing; Normal input
// reads tangent-space normal RGB. The value is the mean curvature times Radius, so it
// has no units: Combined is 0.5 gray when flat, brighter when convex and darker when
// concave; Convex and Concave are black-to-white masks of one sign. The input's alpha
// and coverage are kept.
enum class CurvatureFxInput : std::uint8_t { height, normal };
enum class CurvatureFxOutput : std::uint8_t { combined, convex, concave };

template <class T> inline constexpr auto curvature_fx_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto curvature_fx_enum_names<CurvatureFxInput> =
    std::array<std::string_view, 2>{"height", "normal"};
template <> inline constexpr auto curvature_fx_enum_names<CurvatureFxOutput> =
    std::array<std::string_view, 3>{"combined", "convex", "concave"};
inline constexpr std::array<std::string_view, 2> kCurvatureFxInputLabels{"Height", "Normal"};
inline constexpr std::array<std::string_view, 3> kCurvatureFxOutputLabels{"Combined", "Convex", "Concave"};
inline constexpr std::array<std::string_view, 2> kCurvatureFxNormalTypeLabels{"OpenGL", "DirectX"};

template <class T> constexpr std::string_view curvature_fx_enum_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < curvature_fx_enum_names<T>.size() ? curvature_fx_enum_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_curvature_fx_enum(std::string_view text) noexcept {
  for (std::size_t i = 0; i < curvature_fx_enum_names<T>.size(); ++i)
    if (curvature_fx_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

struct CurvatureFxSettings final {
  CurvatureFxInput input{CurvatureFxInput::height};
  NormalMapSource source{NormalMapSource::luma};               // Height input only.
  NormalMapConvention convention{NormalMapConvention::opengl}; // Normal input only.
  double depth{4.0};      // Owner-local height of white, Normal Map's Strength scale. Height input only.
  double radius{1.0};     // Owner-local smoothing (Height input) and the scale of the value.
  CurvatureFxOutput output{CurvatureFxOutput::combined};
  double intensity{1.0};  // 1 is 100 %.
  friend bool operator==(const CurvatureFxSettings&, const CurvatureFxSettings&) = default;
};

struct CurvatureFxPatch final {
  std::optional<CurvatureFxInput> input;
  std::optional<NormalMapSource> source;
  std::optional<NormalMapConvention> convention;
  std::optional<double> depth;
  std::optional<double> radius;
  std::optional<CurvatureFxOutput> output;
  std::optional<double> intensity;
  friend bool operator==(const CurvatureFxPatch&, const CurvatureFxPatch&) = default;
};

struct CurvatureFxParameter final {
  std::string_view property, label;
  double CurvatureFxSettings::* member;
  std::optional<double> CurvatureFxPatch::* patch;
  double minimum, maximum, neutral;
};
// Every numeric setting is a per-pixel Field target. Mask mode fades Depth and
// Intensity to zero (flat) and Radius to its smallest value.
inline constexpr std::array<CurvatureFxParameter, 3> kCurvatureFxParameters{{
    {"curvature.depth", "Depth", &CurvatureFxSettings::depth, &CurvatureFxPatch::depth, 0, 100, 0},
    {"curvature.radius", "Radius", &CurvatureFxSettings::radius, &CurvatureFxPatch::radius, .1, 100, .1},
    {"curvature.intensity", "Intensity", &CurvatureFxSettings::intensity, &CurvatureFxPatch::intensity, 0, 10, 0},
}};

// Source Channel and Depth read Height input only, Normal Type Normal input only.
[[nodiscard]] constexpr bool curvature_fx_property_applies(const CurvatureFxSettings& value,
                                                           std::string_view property) noexcept {
  if (property == "curvature.source" || property == "curvature.depth") return value.input == CurvatureFxInput::height;
  if (property == "curvature.convention") return value.input == CurvatureFxInput::normal;
  return true;
}

void apply_curvature_fx_patch(CurvatureFxSettings&, const CurvatureFxPatch&);
[[nodiscard]] bool valid_curvature_fx(const CurvatureFxSettings&) noexcept;
} // namespace vecto::core
