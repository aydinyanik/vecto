#pragma once
// FX Graph Merge (docs/features/fx-graph.md, section 14): how Front combines with Back.
// Apply Mode and Blend are the entry's blend_mode and opacity; the Front transform uses
// the Transform FX's `transform` settings.

#include "vecto/core/raster_transform.hpp"

#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {

// Porter-Duff style operators, used with the Normal Apply Mode.
enum class MergeOperator { over, in, held_out, atop, xor_, under, mask, stencil };

template <class T> inline constexpr auto merge_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto merge_enum_names<MergeOperator> = std::array<std::string_view, 8>{
    "over", "in", "held_out", "atop", "xor", "under", "mask", "stencil"};

template <class T> constexpr std::string_view merge_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < merge_enum_names<T>.size() ? merge_enum_names<T>[index] : "";
}
template <class T> constexpr std::optional<T> parse_merge_enum(std::string_view text) {
  for (std::size_t i = 0; i < merge_enum_names<T>.size(); ++i)
    if (merge_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

struct MergeSettings final {
#define MERGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "merge_fields.inc"
#undef MERGE_FIELD
  friend bool operator==(const MergeSettings&, const MergeSettings&) = default;
};

struct MergePatch final {
#define MERGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "merge_fields.inc"
#undef MERGE_FIELD
  friend bool operator==(const MergePatch&, const MergePatch&) = default;
};

inline void apply_merge_patch(MergeSettings& value, const MergePatch& patch) {
#define MERGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "merge_fields.inc"
#undef MERGE_FIELD
}

// Whether Merge moves Front: its transform settings differ from the Transform FX's
// defaults (Edge, Resampling and Anti-alias only matter when something moves).
[[nodiscard]] inline bool merge_moves_front(const RasterTransformSettings& t) noexcept {
  const bool scaled = t.scale_x != 1.0 || (!t.uniform_scale && t.scale_y != 1.0);
  return t.position_x != 0.0 || t.position_y != 0.0 || t.rotation != 0.0 || scaled || t.wrap;
}

inline bool valid_merge(const MergeSettings& value) {
  const auto valid = [](const auto& field, double low, double high) {
    using T = std::remove_cvref_t<decltype(field)>;
    if constexpr (std::is_enum_v<T>) return !merge_enum_name(field).empty();
    else return std::isfinite(double(field)) && double(field) >= low && double(field) <= high;
  };
#define MERGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (!valid(value.MEMBER, LOW, HIGH)) return false;
#include "merge_fields.inc"
#undef MERGE_FIELD
  return true;
}

}  // namespace vecto::core
