#pragma once
#include "vecto/core/document_primitives.hpp"
#include <cmath>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class SliceOverlap { allow, limit, push };
inline std::string_view slice_overlap_name(SliceOverlap value) {
  switch (value) {
    case SliceOverlap::allow: return "allow";
    case SliceOverlap::limit: return "limit";
    case SliceOverlap::push: return "push";
  }
  return {};
}
inline std::optional<SliceOverlap> parse_slice_overlap(std::string_view value) {
  if (value == "allow") return SliceOverlap::allow;
  if (value == "limit") return SliceOverlap::limit;
  if (value == "push") return SliceOverlap::push;
  return {};
}
struct SliceExtendIntent final {
  // Authored curves, or an explicit Group of curves, sampled before pushing.
  std::optional<Uuid> cutters;
  double distance{50};
  double blend_width{};
  double minimum_gap{};
  double soft_limit{};
  SliceOverlap overlap{SliceOverlap::push};
  bool symmetric{};
  bool reverse{};
  bool extend_ends{true};
  bool smooth{true};
  friend bool operator==(const SliceExtendIntent&, const SliceExtendIntent&) = default;
};
inline bool valid_slice_extend(const SliceExtendIntent& value) {
  return (!value.cutters || is_uuid_v7(value.cutters->text())) &&
      std::isfinite(value.distance) && std::abs(value.distance) <= 1e6 &&
      std::isfinite(value.blend_width) && value.blend_width >= 0 && value.blend_width <= 1e6 &&
      std::isfinite(value.minimum_gap) && value.minimum_gap >= 0 && value.minimum_gap <= 1e6 &&
      std::isfinite(value.soft_limit) && value.soft_limit >= 0 && value.soft_limit <= 1e6 &&
      !slice_overlap_name(value.overlap).empty();
}
} // namespace vecto::core
