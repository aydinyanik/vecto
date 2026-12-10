#pragma once

#include "vecto/core/match_const.hpp"
#include <concepts>
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {

// Anchor UUIDs survive contour reordering. Coordinates are path-local; handle
// channels are vectors relative to the anchor, never world-space endpoints.
inline constexpr std::string_view kPathPointAnimationPrefix = "path.point.";
inline constexpr std::array<std::string_view, 7> kPathPointAnimationFields{
    "position.x", "position.y", "incoming.x", "incoming.y",
    "outgoing.x", "outgoing.y", "corner_radius"};

inline std::string path_point_animation_property(const Uuid& anchor, std::string_view field) {
  return std::string(kPathPointAnimationPrefix) + anchor.text() + "." + std::string(field);
}

template <class Path> requires std::same_as<std::remove_const_t<Path>, PathIntent>
match_const_t<Path, PathAnchorIntent>* path_point_animation_target(Path& path, std::string_view property) noexcept {
  if (!property.starts_with(kPathPointAnimationPrefix)) return nullptr;
  property.remove_prefix(kPathPointAnimationPrefix.size());
  if (property.size() < 38 || property[36] != '.') return nullptr;
  for (auto& contour : path.contours) for (auto& anchor : contour.anchors)
    if (anchor.id.text() == property.substr(0, 36)) return &anchor;
  return nullptr;
}

// Whether the contour's anchor at `index` carries a corner radius.
inline bool path_point_corner_channel(const PathContourIntent& contour, std::size_t index) noexcept {
  const auto& anchor = contour.anchors[index];
  return (contour.closed || (index > 0 && index + 1 < contour.anchors.size())) &&
      (anchor.type == PathPointType::sharp || anchor.type == PathPointType::corner);
}
inline bool path_point_corner_channel(const PathIntent& path, const Uuid& id) noexcept {
  for (const auto& contour : path.contours)
    for (std::size_t i = 0; i < contour.anchors.size(); ++i)
      if (contour.anchors[i].id == id) return path_point_corner_channel(contour, i);
  return false;
}

inline std::optional<double> path_point_animation_base(
    const PathIntent& path, std::string_view property) noexcept {
  const auto* anchor = path_point_animation_target(path, property);
  if (!anchor) return {};
  const auto field = property.substr(kPathPointAnimationPrefix.size() + 37);
  if (field == "position.x") return anchor->position.x;
  if (field == "position.y") return anchor->position.y;
  // A sharp point has collapsed handles, so it can be the first keyed pose
  // before the user pulls out handles or invokes Smooth in the Node tool.
  if (field == "incoming.x") return anchor->incoming.value_or(Point{}).x;
  if (field == "incoming.y") return anchor->incoming.value_or(Point{}).y;
  if (field == "outgoing.x") return anchor->outgoing.value_or(Point{}).x;
  if (field == "outgoing.y") return anchor->outgoing.value_or(Point{}).y;
  if (field == "corner_radius" && path_point_corner_channel(path, anchor->id))
    return anchor->corner_radius.value_or(0.0);
  return {};
}

}  // namespace vecto::core
