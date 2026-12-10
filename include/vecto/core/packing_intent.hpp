#pragma once
#include "vecto/core/document_primitives.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::core {
// Source children, placement parameters and Field references are authored intent.
// No placement or collision cache belongs in this structure.
struct PackingIntent final {
  double width{800}, height{600};
  double count{150}, seed{};
  double minimum_scale{0.2}, maximum_scale{1.0};
  double padding{2.0};
  double rotation_min{-90}, rotation_max{90}, rotation_step{30};
  bool fixed_layout{};
  std::optional<Uuid> scale_field, mask_field;
  friend bool operator==(const PackingIntent&, const PackingIntent&) = default;
};
[[nodiscard]] inline bool valid_packing_intent(const PackingIntent& p) noexcept {
  const double numbers[]{p.width, p.height, p.count, p.seed, p.minimum_scale,
    p.maximum_scale, p.padding, p.rotation_min, p.rotation_max, p.rotation_step};
  return std::ranges::all_of(numbers, [](double x) { return std::isfinite(x); }) &&
    p.width >= 1 && p.width <= 100000 && p.height >= 1 && p.height <= 100000 &&
    p.count >= 0 && p.count <= 2000 && std::floor(p.count) == p.count &&
    p.seed >= 0 && p.seed <= 2147483647 && std::floor(p.seed) == p.seed &&
    p.minimum_scale >= 0.001 && p.maximum_scale >= p.minimum_scale && p.maximum_scale <= 100 &&
    p.padding >= 0 && p.padding <= 1000 && p.rotation_min >= -360 &&
    p.rotation_max <= 360 && p.rotation_max >= p.rotation_min &&
    p.rotation_step >= 0 && p.rotation_step <= 360;
}
} // namespace vecto::core
