#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "point_ids.hpp"
#include "replacement_validation.hpp"
#include "transform_validation.hpp"
#include "dimension_conversion.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_transform;

bool finite_point(Point value) noexcept {
  return is_finite(value.x) && is_finite(value.y);
}

}  // namespace

std::string_view path_point_type_name(PathPointType value) noexcept {
  switch (value) {
    case PathPointType::sharp: return "sharp";
    case PathPointType::corner: return "corner";
    case PathPointType::smooth: return "smooth";
    case PathPointType::symmetric: return "symmetric";
  }
  return "sharp";
}

std::optional<PathPointType> parse_path_point_type(std::string_view value) noexcept {
  if (value == "sharp") return PathPointType::sharp;
  if (value == "corner") return PathPointType::corner;
  if (value == "smooth") return PathPointType::smooth;
  if (value == "symmetric") return PathPointType::symmetric;
  return std::nullopt;
}

bool valid_path_intent(const PathIntent& value) noexcept {
  if (!is_uuid_v7(value.id.text()) || !finite_transform(value.transform)) return false;
  double previous_pressure_position = -1.0;
  for (const auto& knot : value.pressure_profile) {
    if (!is_finite(knot.position) || !is_finite(knot.pressure) ||
        !is_finite(knot.tilt_x) || !is_finite(knot.tilt_y) || !is_finite(knot.velocity) ||
        std::abs(knot.tilt_x)>1 || std::abs(knot.tilt_y)>1 || knot.velocity<0 || knot.velocity>1000000 ||
        !is_finite(knot.roll) || std::abs(knot.roll)>1 ||
        knot.position < 0.0 || knot.position > 1.0 ||
        knot.pressure < 0.0 || knot.pressure > 1.0 ||
        knot.position < previous_pressure_position)
      return false;
    previous_pressure_position = knot.position;
  }
  if (!value.pressure_profile.empty() &&
      (value.pressure_profile.front().position != 0.0 ||
       value.pressure_profile.back().position != 1.0))
    return false;
  std::unordered_set<std::string> ids;
  std::unordered_set<std::uint32_t> point_ids;
  for (const auto& contour : value.contours) {
    if (!is_uuid_v7(contour.id.text()) || !ids.insert(contour.id.text()).second) return false;
    const std::size_t expected = contour.closed ? contour.anchors.size() :
        (contour.anchors.empty() ? 0 : contour.anchors.size() - 1);
    if ((contour.closed && contour.anchors.size() < 2) ||
        contour.segments.size() != expected) return false;
    for (const auto& anchor : contour.anchors) {
      if (anchor.point_id && !point_ids.insert(*anchor.point_id).second) return false;
      if (!is_uuid_v7(anchor.id.text()) || !ids.insert(anchor.id.text()).second ||
          !finite_point(anchor.position) ||
          (anchor.incoming && !finite_point(*anchor.incoming)) ||
          (anchor.outgoing && !finite_point(*anchor.outgoing)) ||
          (anchor.binding && (!is_uuid_v7(anchor.binding->controller.text()) ||
                              !finite_point(anchor.binding->bind_position))) ||
          (anchor.corner_radius &&
           (!is_finite(*anchor.corner_radius) || *anchor.corner_radius < 0.0)) ||
          (anchor.corner_radius &&
           (anchor.type == PathPointType::smooth ||
            anchor.type == PathPointType::symmetric))) return false;
    }
    for (const auto& segment : contour.segments) {
      if (!is_uuid_v7(segment.text()) || !ids.insert(segment.text()).second) return false;
    }
  }
  std::unordered_set<std::string> anchors;
  for (const auto& contour : value.contours)
    for (const auto& anchor : contour.anchors) anchors.insert(anchor.id.text());
  for (const auto& tag : value.point_selection_tags) {
    if (!is_uuid_v7(tag.id.text()) || !ids.insert(tag.id.text()).second ||
        tag.name.empty() || tag.name.size() > 256 ||
        tag.name.find_first_not_of(" \t\r\n") == std::string::npos) return false;
    std::string previous;
    for (const auto& member : tag.members) {
      if (!anchors.contains(member.text()) || member.text() <= previous) return false;
      previous = member.text();
    }
  }
  return true;
}

bool Document::replace_point_selection_tags(const Uuid& owner,
                                             std::vector<PointSelectionTag> tags) {
  auto* path = mutable_find<PathIntent>(owner);
  if (!path || effective_lock(owner, LockScope::transform) ||
      effective_lock(owner, LockScope::selection)) return false;
  auto candidate = *path;
  candidate.point_selection_tags = std::move(tags);
  if (!valid_path_intent(candidate)) return false;
  if (path->point_selection_tags == candidate.point_selection_tags) return true;
  path->point_selection_tags = std::move(candidate.point_selection_tags);
  std::vector<Uuid> affected{owner};
  for(auto& c:physics_constraints_)for(auto* e:{&c.a,&c.b})if(e->owner==owner&&e->tag) {
    if(std::ranges::find(path->point_selection_tags,*e->tag,&PointSelectionTag::id)==path->point_selection_tags.end()) {
      e->tag.reset();e->offset={};e->use_object_pivot=true;
      e->reduction=AttachmentReduction::centroid;
    }
    affected.push_back(c.id);
  }
  for(const auto& force:physics_forces_)if(!force.all_bodies&&std::ranges::any_of(force.targets,[&](const auto& target){
      return target.owner==owner&&target.application==ForceApplication::selected_anchors;
    }))affected.push_back(force.id);
  mark_changed(affected,false);
  return true;
}

const std::vector<PathIntent>& Document::paths() const noexcept { return paths_; }

const PathIntent* Document::find_path(const Uuid& id) const noexcept {
  return indexed(paths_, id);
}

Uuid Document::create_path(const HierarchyTarget& target, TransformIntent transform) {
  return create_path(target, transform, {}, {});
}

Uuid Document::create_path(const HierarchyTarget& target, TransformIntent transform,
                           std::vector<PathContourIntent> contours) {
  return create_path(target, transform, std::move(contours), {});
}

Uuid Document::create_path(
    const HierarchyTarget& target, TransformIntent transform,
    std::vector<PathContourIntent> contours,
    std::vector<PathPressureKnot> pressure_profile) {
  const auto* board = find_artboard(target.artboard);
  if (!finite_transform(transform) || !board ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  PathIntent value;
  value.id = make_uuid_v7();
  value.transform = transform;
  value.contours = std::move(contours);
  value.pressure_profile = std::move(pressure_profile);
  if (!detail::assign_point_ids(value) || !valid_path_intent(value)) return {};
  append(paths_, value);
  if (!attach(value.id, target)) {
    pop_back(paths_);
    return {};
  }
  appearance.add_default_appearance(value.id, StrokeIntent{make_uuid_v7(), StrokeIntent{}.color, 3.0, StrokeCap::round});
  mark_changed({value.id}, true);
  return value.id;
}

void prune_point_selection_tags(PathIntent& path) {
  if (path.point_selection_tags.empty()) return;
  std::unordered_set<std::string> surviving;
  for (const auto& contour : path.contours)
    for (const auto& anchor : contour.anchors) surviving.insert(anchor.id.text());
  for (auto& tag : path.point_selection_tags)
    std::erase_if(tag.members, [&](const Uuid& member) { return !surviving.contains(member.text()); });
}

bool Document::replace_path(const Uuid& id, PathIntent replacement) noexcept {
  // Point editing writes a 3D Spline's flattened curve through the same call.
  if (splines_3d.find(id)) return splines_3d.replace_curve(id, std::move(replacement));
  if (const auto* before = find_path(id)) detail::reset_duplicated_point_ids(*before, replacement);
  if (!detail::assign_point_ids(replacement)) return false;
  auto* found = mutable_find<PathIntent>(id);
  if (found) {
    replacement.point_selection_tags = found->point_selection_tags;
    prune_point_selection_tags(replacement);
  }
  if (replacement.id != id || !detail::valid_path_replacement(replacement, found)) return false;
  // Topology stays authored. Do not leave tracks pointing at removed anchors
  // or ineligible corners; the user can clear those tracks first.
  for (const auto& track : base_animation_tracks())
    if (track.owner == id && track.property.starts_with(kPathPointAnimationPrefix) &&
        !path_point_animation_base(replacement, track.property)) return false;
  *found = std::move(replacement);
  mark_changed({id}, false);
  return true;
}

bool Document::replace_path_pressure(
    const Uuid& id, std::vector<PathPressureKnot> pressure_profile) noexcept {
  auto* found = mutable_find<PathIntent>(id);
  if (!found) return false;
  auto replacement = *found;
  replacement.pressure_profile = std::move(pressure_profile);
  if (!valid_path_intent(replacement)) return false;
  *found = std::move(replacement);
  mark_paint_changed({id});
  return true;
}

bool Document::replace_with_path(const Uuid& source, PathIntent replacement) noexcept {
  if (!detail::assign_point_ids(replacement)) return false;
  if (replacement.id != source || !valid_path_intent(replacement) || find_path(source))
    return false;
  const auto* primitive = find_primitive(source);
  if (!primitive) return false;
  const auto expected_parent = primitive->parent;
  const auto& expected_children = primitive->children;
  if (replacement.parent != expected_parent || replacement.children != expected_children)
    return false;
  replacement.layout_item = object_of(source)->layout_item;
  remap_dimension_attachments(*this, source, replacement);
  erase_where(primitives_, [&](const auto& item) { return item.id == source; });
  append(paths_, std::move(replacement));
  mark_changed({source}, true);
  return true;
}

}  // namespace vecto::core
