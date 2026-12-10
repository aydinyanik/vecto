#pragma once

#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <limits>

namespace vecto::core {
inline constexpr std::string_view kTransformPrefix = "transform.prefix.";
inline constexpr std::size_t kMaximumTransformPrefixes = 256;
inline constexpr std::array<std::string_view, 7> kTransformPrefixChannels{
    "position.x", "position.y", "rotation", "scale.x", "scale.y", "origin.x", "origin.y"};

[[nodiscard]] inline TransformIntent transform_prefix_local(const TransformPrefix& p) {
  TransformIntent result;
  result.position = p.position; result.rotation = p.rotation;
  result.scale = p.scale; result.origin = p.origin; result.affine = p.affine;
  result.animation_space = p.animation_space;
  return result;
}
[[nodiscard]] inline bool retain_transform_prefix_affine(TransformPrefix& p) noexcept {
  if (!p.affine) return true;
  auto local = transform_prefix_local(p);
  local.affine.reset(); local.animation_space.reset();
  const auto trs_inverse = inverse(affine_from(local));
  if (!trs_inverse) return false;
  const auto& a = *p.affine;
  auto residual = compose(AffineTransform{a[0], a[1], a[2], a[3], a[4], a[5]}, *trs_inverse);
  if (p.animation_space) {
    const auto& s = *p.animation_space;
    residual = compose({s[0], s[1], s[2], s[3], s[4], s[5]}, residual);
  }
  const std::array<double, 6> coefficients{residual.a, residual.b, residual.c, residual.d, residual.tx, residual.ty};
  if (!std::ranges::all_of(coefficients, [](double v) { return is_finite(v); })) return false;
  // A = residual * authored TRS. Channel edits must never discard the residual.
  p.animation_space = coefficients;
  p.affine.reset();
  return true;
}
[[nodiscard]] inline TransformPrefix make_transform_prefix(const TransformIntent& t) {
  TransformPrefix p{make_uuid_v7(), t.position, t.rotation, t.scale, t.origin, t.affine};
  if (!retain_transform_prefix_affine(p)) {
    // Singular authored TRS has no inverse: expose identity controls inside the
    // exact frozen mapping instead of approximating or dropping that mapping.
    p.position = {}; p.rotation = 0; p.scale = {1, 1}; p.origin = {};
    p.animation_space = p.affine; p.affine.reset();
  }
  return p;
}
template <typename Prefix>
auto transform_prefix_channel(Prefix& p, std::string_view channel) noexcept -> decltype(&p.rotation) {
  if (channel == "position.x") return &p.position.x;
  if (channel == "position.y") return &p.position.y;
  if (channel == "rotation") return &p.rotation;
  if (channel == "scale.x") return &p.scale.x;
  if (channel == "scale.y") return &p.scale.y;
  if (channel == "origin.x") return &p.origin.x;
  if (channel == "origin.y") return &p.origin.y;
  return nullptr;
}
template <typename Transform>
auto transform_prefix_target(Transform& t, std::string_view property) noexcept
    -> decltype(&t.prefixes.front()) {
  if (!property.starts_with(kTransformPrefix)) return nullptr;
  property.remove_prefix(kTransformPrefix.size());
  if (property.size() <= 37 || property[36] != '.') return nullptr;
  for (auto& p : t.prefixes)
    if (property.substr(0, 36) == p.id.text() && transform_prefix_channel(p, property.substr(37))) return &p;
  return nullptr;
}
[[nodiscard]] inline std::string transform_prefix_property(const Uuid& id, std::string_view channel) {
  return std::string(kTransformPrefix) + id.text() + "." + std::string(channel);
}
[[nodiscard]] inline std::optional<double> transform_prefix_default(std::string_view property) noexcept {
  if (!property.starts_with(kTransformPrefix) || property.size() <= kTransformPrefix.size() + 37) return std::nullopt;
  const TransformPrefix defaults;
  const auto* value = transform_prefix_channel(defaults, property.substr(kTransformPrefix.size() + 37));
  return value ? std::optional{*value} : std::nullopt;
}
[[nodiscard]] inline AffineTransform transform_input_matrix(const TransformIntent& t) noexcept {
  AffineTransform result;
  if (t.animation_space) {
    const auto& p = *t.animation_space;
    result = {p[0], p[1], p[2], p[3], p[4], p[5]};
  }
  for (const auto& p : t.prefixes) result = compose(result, affine_from(transform_prefix_local(p)));
  return result;
}
[[nodiscard]] inline bool valid_transform_prefixes(const TransformIntent& t) noexcept {
  if (t.prefixes.size() > kMaximumTransformPrefixes) return false;
  for (std::size_t i = 0; i < t.prefixes.size(); ++i) {
    const auto& p = t.prefixes[i];
    if (!is_uuid_v7(p.id.text())) return false;
    for (std::size_t j = 0; j < i; ++j) if (t.prefixes[j].id == p.id) return false;
    for (auto channel : kTransformPrefixChannels)
      if (!is_finite(*transform_prefix_channel(p, channel))) return false;
    if (p.affine && !std::ranges::all_of(*p.affine, [](double v) { return is_finite(v); })) return false;
    if (p.animation_space && !std::ranges::all_of(*p.animation_space, [](double v) { return is_finite(v); })) return false;
  }
  return true;
}
} // namespace vecto::core
