#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include <array>
#include <concepts>
#include <utility>

namespace vecto::core {
inline constexpr std::string_view kGridWarpAnimationPrefix = "grid_warp.point.";
inline constexpr std::array<std::string_view, 7> kGridWarpAnimationFields{
    "position.x", "position.y", "handle_u.x", "handle_u.y", "handle_v.x", "handle_v.y", "linked"};

inline std::string grid_warp_animation_property(const Uuid& point, std::string_view field) {
  return std::string(kGridWarpAnimationPrefix) + point.text() + "." + std::string(field);
}

template<class Knot, class Visitor>
bool visit_grid_warp_knot_field(Knot& knot, std::string_view field, Visitor&& visit) {
  if (field == "position.x") return visit(knot.position.x);
  if (field == "position.y") return visit(knot.position.y);
  if (field == "handle_u.x") return visit(knot.handle_u.x);
  if (field == "handle_u.y") return visit(knot.handle_u.y);
  if (field == "handle_v.x") return visit(knot.handle_v.x);
  if (field == "handle_v.y") return visit(knot.handle_v.y);
  if (field == "linked") return visit(knot.linked);
  return false;
}

template<class Bend, class Visitor> requires std::same_as<std::remove_const_t<Bend>, BendIntent>
bool visit_grid_warp_animation(Bend& bend, std::string_view property, Visitor&& visit) {
  if (bend.kind != DeformerKind::grid_warp || !property.starts_with(kGridWarpAnimationPrefix)) return false;
  const auto tail = property.substr(kGridWarpAnimationPrefix.size());
  for (auto& knot : bend.grid_knots) {
    if (tail.starts_with(knot.id.text()) && tail.size() > knot.id.text().size() && tail[knot.id.text().size()] == '.')
      return visit_grid_warp_knot_field(knot, tail.substr(knot.id.text().size() + 1), std::forward<Visitor>(visit));
  }
  return false;
}

// Topology remains static. Even disabled tracks retain their knot identities.
inline bool valid_grid_warp_animation(const Document& document, const BendIntent& replacement) {
  for (const auto& track : document.base_animation_tracks())
    if (track.owner == replacement.id && track.property.starts_with(kGridWarpAnimationPrefix) &&
        !visit_grid_warp_animation(replacement, track.property, [](const auto&) { return true; })) return false;
  return true;
}
}  // namespace vecto::core
