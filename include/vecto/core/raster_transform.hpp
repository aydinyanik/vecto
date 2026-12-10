#pragma once
#include "vecto/core/resampling.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class RasterTransformEdge { transparent, clamp, repeat, mirror };
inline constexpr std::array<std::string_view, 4> raster_transform_edge_names{
    "transparent", "clamp", "repeat", "mirror"};
constexpr std::string_view raster_transform_edge_name(RasterTransformEdge value) {
  const auto index = static_cast<std::size_t>(value);
  return index < raster_transform_edge_names.size() ? raster_transform_edge_names[index] : "";
}
constexpr std::optional<RasterTransformEdge> parse_raster_transform_edge(std::string_view value) {
  for (std::size_t i = 0; i < raster_transform_edge_names.size(); ++i)
    if (raster_transform_edge_names[i] == value) return static_cast<RasterTransformEdge>(i);
  return {};
}
// Owner-local raster transform. Pivot is an offset from the incoming stage's
// unpadded center. Linked scale uses X for both axes, retaining authored Y.
struct RasterTransformSettings final {
#define TRANSFORM_FX_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "raster_transform_fields.inc"
#undef TRANSFORM_FX_FIELD
  friend bool operator==(const RasterTransformSettings&, const RasterTransformSettings&) = default;
};
struct RasterTransformPatch final {
#define TRANSFORM_FX_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "raster_transform_fields.inc"
#undef TRANSFORM_FX_FIELD
  friend bool operator==(const RasterTransformPatch&, const RasterTransformPatch&) = default;
};
inline void apply_raster_transform_patch(RasterTransformSettings& value, const RasterTransformPatch& patch) {
#define TRANSFORM_FX_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "raster_transform_fields.inc"
#undef TRANSFORM_FX_FIELD
}
template<class T> bool valid_raster_transform_field(T value, double low, double high) {
  if constexpr (std::is_same_v<T, PaintResampling>) return !paint_resampling_name(value).empty();
  else if constexpr (std::is_enum_v<T>) return !raster_transform_edge_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_raster_transform(const RasterTransformSettings& value) {
#define TRANSFORM_FX_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_raster_transform_field(value.MEMBER, LOW, HIGH)) return false;
#include "raster_transform_fields.inc"
#undef TRANSFORM_FX_FIELD
  return true;
}
} // namespace vecto::core
