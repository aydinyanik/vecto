#pragma once
// Per-position contour AO shared by Fields and Fill. Distance/Bias are world units;
// Spread is the angular aperture of the normal's hemisphere, never a spatial blur.
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class CurvatureMode : std::uint8_t { concave, convex, both };
enum class CurvatureSide : std::uint8_t { inside, outside, both };
enum class CurvatureOcclusionSources : std::uint8_t { self, other_sources, both };
// Curvature Fill only: how the lobes select a ramp position.
enum class CurvatureRampMapping : std::uint8_t { influence, signed_lobes };

template <class T> inline constexpr auto curvature_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto curvature_names<CurvatureMode> =
    std::array<std::string_view, 3>{"concave", "convex", "both"};
template <> inline constexpr auto curvature_names<CurvatureSide> =
    std::array<std::string_view, 3>{"inside", "outside", "both"};
template <> inline constexpr auto curvature_names<CurvatureOcclusionSources> =
    std::array<std::string_view, 3>{"self", "other_sources", "both"};
template <> inline constexpr auto curvature_names<CurvatureRampMapping> =
    std::array<std::string_view, 2>{"influence", "signed"};
template <class T> constexpr std::string_view curvature_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < curvature_names<T>.size() ? curvature_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_curvature(std::string_view text) noexcept {
  for (std::size_t i = 0; i < curvature_names<T>.size(); ++i)
    if (text == curvature_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}

struct CurvatureSettings final {
  CurvatureMode mode{CurvatureMode::concave};
  double spread{0.8};
  CurvatureSide side{CurvatureSide::both};
  double falloff{1.0};
  double threshold{};
  double concave_strength{1.0};
  double convex_strength{1.0};
  double occlusion_distance{40.0};
  double bias{0};
  CurvatureOcclusionSources occlusion_sources{CurvatureOcclusionSources::self};
  friend bool operator==(const CurvatureSettings&, const CurvatureSettings&) = default;
};

[[nodiscard]] inline bool valid_curvature_settings(const CurvatureSettings& value) noexcept {
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE) if (curvature_name(value.M).empty()) return false;
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  return true;
}

// Curvature Field reference lists (structural, not animatable): "field.curvature_sources."
// and "field.curvature_occluders." with the Object Field list actions (add, clear and
// per-entry "<uuid>.source" / "<uuid>.remove").
inline constexpr std::string_view kFieldCurvatureSourcesPrefix = "field.curvature_sources.";
inline constexpr std::string_view kFieldCurvatureOccludersPrefix = "field.curvature_occluders.";
inline constexpr std::size_t kMaxCurvatureListEntries = 256;

}  // namespace vecto::core
