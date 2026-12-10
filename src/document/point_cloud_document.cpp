#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/point_population.hpp"
#include "point_ids.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_transform;

bool valid_point_data(const PointCloudPoint& point) noexcept {
  return is_finite(point.position.x) && is_finite(point.position.y) &&
      std::abs(point.position.x) <= kMaximumPointCloudCoordinate &&
      std::abs(point.position.y) <= kMaximumPointCloudCoordinate &&
      is_finite(point.rotation) && std::abs(point.rotation) <= 1000000000.0 &&
      valid_point_attributes(point);
}

bool valid_point_cloud(const PointCloudIntent& value) noexcept {
  if (value.points.size() > kMaximumPointCloudPoints ||
      !is_finite(value.display_size) || value.display_size < 1.0 ||
      value.display_size > 24.0)
    return false;
  std::unordered_set<std::string> ids;
  ids.reserve(value.points.size());
  return std::ranges::all_of(value.points, [&](const PointCloudPoint& point) {
    return is_uuid_v7(point.id.text()) && ids.insert(point.id.text()).second &&
        valid_point_data(point);
  });
}

}  // namespace

const std::vector<PointCloudIntent>& Document::point_clouds() const noexcept {
  return point_clouds_;
}

const PointCloudIntent* Document::find_point_cloud(const Uuid& id) const noexcept {
  return indexed(point_clouds_, id);
}

Uuid Document::create_point_cloud(const HierarchyTarget& target,
                                  TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  PointCloudIntent value;
  value.id = make_uuid_v7();
  value.transform = std::move(transform);
  if (!board || !finite_transform(value.transform) ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true)))
    return {};
  append(point_clouds_, value);
  if (!attach(value.id, target)) {
    pop_back(point_clouds_);
    return {};
  }
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::replace_point_cloud(const Uuid& id,
                                   PointCloudIntent replacement) noexcept {
  if (const auto* before = find_point_cloud(id))
    detail::reset_duplicated_point_ids(before->points, replacement.points);
  if (!detail::assign_point_ids(replacement.points)) return false;
  auto* found = mutable_find<PointCloudIntent>(id);
  if (!found || replacement.id != id || replacement.parent != found->parent ||
      replacement.children != found->children || !valid_point_cloud(replacement))
    return false;
  const bool geometry_changed = replacement.points != found->points ||
      replacement.transform != found->transform || replacement.effectors != found->effectors ||
      replacement.enabled != found->enabled || replacement.visibility != found->visibility;
  const auto before = *found;
  *found = std::move(replacement);
  if (!finite()) {
    *found = before;
    return false;
  }
  if (geometry_changed) mark_changed({id}, false);
  else mark_paint_changed({id});
  return true;
}

bool Document::replace_point_cloud_points(
    const Uuid& id, std::vector<PointCloudPoint> points) noexcept {
  if (const auto* before = find_point_cloud(id))
    detail::reset_duplicated_point_ids(before->points, points);
  if (!detail::assign_point_ids(points)) return false;
  auto* found = mutable_find<PointCloudIntent>(id);
  if (!found || points == found->points ||
      points.size() > kMaximumPointCloudPoints ||
      !std::ranges::all_of(points, valid_point_data)) return false;
  std::size_t inherited_cursor{};
  const bool inherited_identities = std::ranges::all_of(
      points, [&](const PointCloudPoint& point) {
        while (inherited_cursor < found->points.size() &&
               found->points[inherited_cursor].id != point.id)
          ++inherited_cursor;
        return inherited_cursor++ < found->points.size();
      });
  auto before = std::move(found->points);
  found->points = std::move(points);
  if (!inherited_identities && !finite()) {
    found->points = std::move(before);
    return false;
  }
  mark_changed({id}, false);
  return true;
}

}  // namespace vecto::core
