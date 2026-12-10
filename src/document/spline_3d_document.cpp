// 3D Spline storage and structural edits (docs/features/splines-3d.md).
#include "vecto/core/spline_3d.hpp"

#include "vecto/core/document_node_access.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "point_ids.hpp"
#include "replacement_validation.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace vecto::core {
namespace {

bool zero_depth(const Spline3DAnchorDepth& value) noexcept {
  return value.position == 0.0 && value.incoming == 0.0 && value.outgoing == 0.0;
}

// Position of every anchor in contour order.
std::unordered_map<Uuid, std::size_t> anchor_order(const PathIntent& curve) {
  std::unordered_map<Uuid, std::size_t> order;
  std::size_t position = 0;
  for (const auto& contour : curve.contours)
    for (const auto& anchor : contour.anchors) order.emplace(anchor.id, position++);
  return order;
}

std::string_view point_field(std::string_view property) noexcept {
  // "path.point." + 36-character anchor id + "."
  const std::size_t prefix = kPathPointAnimationPrefix.size() + 37;
  return property.size() > prefix ? property.substr(prefix) : std::string_view{};
}

bool depth_field(std::string_view field) noexcept {
  return std::ranges::find(kSpline3DPointAnimationFields, field) != kSpline3DPointAnimationFields.end();
}

double lerp(double a, double b, double t) noexcept { return a + (b - a) * t; }

struct FlatCubic final {
  Point p0, p1, p2, p3;
  [[nodiscard]] Point at(double t) const noexcept {
    const double u = 1.0 - t;
    const double a = u * u * u, b = 3.0 * u * u * t, c = 3.0 * u * t * t, d = t * t * t;
    return {a * p0.x + b * p1.x + c * p2.x + d * p3.x, a * p0.y + b * p1.y + c * p2.y + d * p3.y};
  }
};

double distance_squared(Point a, Point b) noexcept {
  return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

// Parameter of the curve point nearest `target`: a coarse scan, then a ternary refinement.
double nearest_parameter(const FlatCubic& cubic, Point target) noexcept {
  constexpr int kSamples = 64;
  double best = 0.0;
  double best_distance = distance_squared(cubic.at(0.0), target);
  for (int sample = 1; sample <= kSamples; ++sample) {
    const double t = static_cast<double>(sample) / kSamples;
    const double distance = distance_squared(cubic.at(t), target);
    if (distance < best_distance) {
      best_distance = distance;
      best = t;
    }
  }
  double low = std::max(0.0, best - 1.0 / kSamples);
  double high = std::min(1.0, best + 1.0 / kSamples);
  for (int step = 0; step < 40; ++step) {
    const double left = low + (high - low) / 3.0;
    const double right = high - (high - low) / 3.0;
    if (distance_squared(cubic.at(left), target) < distance_squared(cubic.at(right), target)) high = right;
    else low = left;
  }
  return (low + high) / 2.0;
}

// An anchor that 2D editing inserted on a segment takes the 3D curve's Z at that
// place, and the segment's two ends keep the split halves of their Z handles, as
// the editing code split their X and Y handles. `before` is the curve the edit
// started from; anchors that are new elsewhere stay in the Z = 0 plane.
void inherit_inserted_depth(const Spline3DIntent& before, Spline3DIntent& after) {
  if (before.depth.empty()) return;
  const auto known = anchor_order(before);
  for (auto& contour : after.contours) {
    const auto source = std::ranges::find(before.contours, contour.id, &PathContourIntent::id);
    if (source == before.contours.end()) continue;
    const std::size_t count = contour.anchors.size();
    for (std::size_t index = 0; index < count; ++index) {
      const auto& inserted = contour.anchors[index];
      if (known.contains(inserted.id)) continue;
      const bool has_previous = index > 0 || contour.closed;
      const bool has_next = index + 1 < count || contour.closed;
      if (!has_previous || !has_next || count < 3) continue;
      const auto& previous = contour.anchors[(index + count - 1) % count];
      const auto& next = contour.anchors[(index + 1) % count];
      // Both neighbors must be the two ends of one segment of the old contour.
      const auto old_previous = std::ranges::find(source->anchors, previous.id, &PathAnchorIntent::id);
      const auto old_next = std::ranges::find(source->anchors, next.id, &PathAnchorIntent::id);
      if (old_previous == source->anchors.end() || old_next == source->anchors.end()) continue;
      const auto old_index = static_cast<std::size_t>(old_previous - source->anchors.begin());
      const auto expected_next = (old_index + 1) % source->anchors.size();
      if (static_cast<std::size_t>(old_next - source->anchors.begin()) != expected_next) continue;

      const auto start = spline_3d_depth(before, previous.id);
      const auto end = spline_3d_depth(before, next.id);
      const Point outgoing = old_previous->outgoing.value_or(Point{});
      const Point incoming = old_next->incoming.value_or(Point{});
      const FlatCubic flat{old_previous->position,
                           {old_previous->position.x + outgoing.x, old_previous->position.y + outgoing.y},
                           {old_next->position.x + incoming.x, old_next->position.y + incoming.y},
                           old_next->position};
      const double t = nearest_parameter(flat, inserted.position);
      const double z0 = start.position;
      const double z1 = start.position + start.outgoing;
      const double z2 = end.position + end.incoming;
      const double z3 = end.position;
      const double a = lerp(z0, z1, t), b = lerp(z1, z2, t), c = lerp(z2, z3, t);
      const double d = lerp(a, b, t), e = lerp(b, c, t);
      const double z = lerp(d, e, t);

      auto inserted_depth = Spline3DAnchorDepth{inserted.id, z, d - z, e - z};
      auto start_depth = spline_3d_depth(after, previous.id);
      auto end_depth = spline_3d_depth(after, next.id);
      start_depth.outgoing = a - z0;
      end_depth.incoming = c - z3;
      set_spline_3d_depth(after, inserted_depth);
      set_spline_3d_depth(after, start_depth);
      set_spline_3d_depth(after, end_depth);
    }
  }
}

// Reversing a contour swaps every anchor's incoming and outgoing handle; their Z
// swaps with them. A contour counts as reversed when the anchor that followed its
// first anchor now precedes it.
void follow_reversed_contours(const Spline3DIntent& before, Spline3DIntent& after) {
  if (after.depth.empty()) return;
  for (const auto& contour : after.contours) {
    if (contour.anchors.size() < 2) continue;
    const auto source = std::ranges::find(before.contours, contour.id, &PathContourIntent::id);
    if (source == before.contours.end()) continue;
    const auto& old = source->anchors;
    const auto first = std::ranges::find(old, contour.anchors[0].id, &PathAnchorIntent::id);
    if (first == old.end()) continue;
    const auto index = static_cast<std::size_t>(first - old.begin());
    const bool has_next = index + 1 < old.size() || source->closed;
    const bool has_previous = index > 0 || source->closed;
    const Uuid& second = contour.anchors[1].id;
    const bool followed = has_next && old[(index + 1) % old.size()].id == second;
    const bool preceded = has_previous && old[(index + old.size() - 1) % old.size()].id == second;
    if (followed || !preceded) continue;
    for (const auto& anchor : contour.anchors) {
      auto depth = spline_3d_depth(after, anchor.id);
      std::swap(depth.incoming, depth.outgoing);
      set_spline_3d_depth(after, depth);
    }
  }
}

}  // namespace

bool valid_spline_3d(const Spline3DIntent& value) noexcept {
  if (!valid_path_intent(value)) return false;
  if (value.depth.empty()) return true;
  const auto order = anchor_order(value);
  std::optional<std::size_t> previous;
  for (const auto& record : value.depth) {
    const auto found = order.find(record.anchor);
    if (found == order.end() || zero_depth(record)) return false;
    if (!is_finite(record.position) || !is_finite(record.incoming) || !is_finite(record.outgoing)) return false;
    if (previous && found->second <= *previous) return false;
    previous = found->second;
  }
  return true;
}

Spline3DAnchorDepth spline_3d_depth(const Spline3DIntent& spline, const Uuid& anchor) noexcept {
  const auto found = std::ranges::find(spline.depth, anchor, &Spline3DAnchorDepth::anchor);
  if (found != spline.depth.end()) return *found;
  Spline3DAnchorDepth none;
  none.anchor = anchor;
  return none;
}

void set_spline_3d_depth(Spline3DIntent& spline, const Spline3DAnchorDepth& value) {
  const auto found = std::ranges::find(spline.depth, value.anchor, &Spline3DAnchorDepth::anchor);
  if (found != spline.depth.end()) {
    if (zero_depth(value)) spline.depth.erase(found);
    else *found = value;
    return;
  }
  if (zero_depth(value)) return;
  spline.depth.push_back(value);
  normalize_spline_3d_depth(spline);
}

void normalize_spline_3d_depth(Spline3DIntent& spline) {
  if (spline.depth.empty()) return;
  const auto order = anchor_order(spline);
  std::erase_if(spline.depth, [&](const Spline3DAnchorDepth& record) {
    return zero_depth(record) || !order.contains(record.anchor);
  });
  std::ranges::stable_sort(spline.depth, {}, [&](const Spline3DAnchorDepth& record) {
    return order.at(record.anchor);
  });
  // A duplicated record keeps its first value.
  const auto repeated = std::ranges::unique(spline.depth, {}, &Spline3DAnchorDepth::anchor);
  spline.depth.erase(repeated.begin(), repeated.end());
}

bool spline_3d_flat(const Spline3DIntent& spline) noexcept {
  return std::ranges::all_of(spline.depth, zero_depth);
}

std::optional<double> spline_3d_point_animation_base(
    const Spline3DIntent& spline, std::string_view property) noexcept {
  const PathIntent& curve = spline;
  const auto* anchor = path_point_animation_target(curve, property);
  if (!anchor) return std::nullopt;
  const auto field = point_field(property);
  if (!depth_field(field)) return path_point_animation_base(curve, property);
  const auto depth = spline_3d_depth(spline, anchor->id);
  if (field == "position.z") return depth.position;
  if (field == "incoming.z") return depth.incoming;
  return depth.outgoing;
}

const PathIntent* find_curve(const Document& document, const Uuid& id) noexcept {
  if (const auto* path = document.find_path(id)) return path;
  return document.splines_3d.find(id);
}

PathIntent* mutable_curve(Document& document, const Uuid& id) {
  if (auto* path = document.mutable_find<PathIntent>(id)) return path;
  return document.mutable_find<Spline3DIntent>(id);
}

Spline3DAnchorPoints spline_3d_anchor_points(
    const Spline3DIntent& spline, const PathAnchorIntent& anchor) noexcept {
  const auto depth = spline_3d_depth(spline, anchor.id);
  const auto incoming = anchor.incoming.value_or(Point{});
  const auto outgoing = anchor.outgoing.value_or(Point{});
  const SpatialPoint position{anchor.position.x, anchor.position.y, depth.position};
  return {position,
          {position.x + incoming.x, position.y + incoming.y, position.z + depth.incoming},
          {position.x + outgoing.x, position.y + outgoing.y, position.z + depth.outgoing}};
}

namespace {

double second_difference(const SpatialPoint& a, const SpatialPoint& b, const SpatialPoint& c) noexcept {
  return std::hypot(a.x - 2.0 * b.x + c.x, a.y - 2.0 * b.y + c.y, a.z - 2.0 * b.z + c.z);
}

// Samples that keep a cubic within `tolerance` of its curve, from the largest second
// difference of its control points (the bound the 2D outline flattening uses).
std::size_t cubic_steps_within(const Spline3DAnchorPoints& from, const Spline3DAnchorPoints& to,
                               double tolerance) noexcept {
  const double bend = std::max(second_difference(from.position, from.outgoing, to.incoming),
                               second_difference(from.outgoing, to.incoming, to.position));
  const double steps = std::ceil(std::sqrt(0.75 * bend / tolerance));
  return static_cast<std::size_t>(std::clamp(steps, 1.0, 1024.0));
}

// `steps_of` chooses the sample count of one curved segment.
template <class Steps>
std::vector<Spline3DPolyline> sampled_polylines(const Spline3DIntent& spline, const Steps& steps_of) {
  std::vector<Spline3DPolyline> result;
  for (const auto& contour : spline.contours) {
    if (contour.anchors.empty()) continue;
    Spline3DPolyline line;
    line.contour = contour.id;
    line.closed = contour.closed;
    std::vector<Spline3DAnchorPoints> points;
    points.reserve(contour.anchors.size());
    for (const auto& anchor : contour.anchors) points.push_back(spline_3d_anchor_points(spline, anchor));
    line.points.push_back(points.front().position);
    const std::size_t segments = contour.closed ? points.size() : points.size() - 1;
    for (std::size_t segment = 0; segment < segments; ++segment) {
      const auto& from = points[segment];
      const auto& to = points[(segment + 1) % points.size()];
      const bool straight = from.outgoing == from.position && to.incoming == to.position;
      const std::size_t count = straight ? 1 : steps_of(from, to);
      for (std::size_t step = 1; step <= count; ++step) {
        const double t = static_cast<double>(step) / static_cast<double>(count);
        const double u = 1.0 - t;
        const double a = u * u * u, b = 3.0 * u * u * t, c = 3.0 * u * t * t, d = t * t * t;
        line.points.push_back({
            a * from.position.x + b * from.outgoing.x + c * to.incoming.x + d * to.position.x,
            a * from.position.y + b * from.outgoing.y + c * to.incoming.y + d * to.position.y,
            a * from.position.z + b * from.outgoing.z + c * to.incoming.z + d * to.position.z});
      }
    }
    result.push_back(std::move(line));
  }
  return result;
}

}  // namespace

std::vector<Spline3DPolyline> spline_3d_polylines(const Spline3DIntent& spline, std::size_t steps) {
  steps = std::max<std::size_t>(steps, 1);
  return sampled_polylines(spline, [steps](const Spline3DAnchorPoints&, const Spline3DAnchorPoints&) {
    return steps;
  });
}

std::vector<Spline3DPolyline> spline_3d_polylines_within(const Spline3DIntent& spline, double tolerance) {
  if (!(tolerance > 0.0) || !std::isfinite(tolerance)) return spline_3d_polylines(spline);
  return sampled_polylines(spline, [tolerance](const Spline3DAnchorPoints& from, const Spline3DAnchorPoints& to) {
    return cubic_steps_within(from, to, tolerance);
  });
}

const std::vector<Spline3DIntent>& Spline3DFamily::all() const noexcept { return doc().splines_3d_; }

const Spline3DIntent* Spline3DFamily::find(const Uuid& id) const noexcept {
  return doc().indexed(doc().splines_3d_, id);
}

Uuid Spline3DFamily::create(const HierarchyTarget& target, const TransformIntent& transform,
                            std::vector<PathContourIntent> contours) {
  const auto* board = doc().find_artboard(target.artboard);
  if (!detail::finite_transform(transform) || !board || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && doc().effective_lock(*target.parent, LockScope::hierarchy, true)))
    return {};
  Spline3DIntent value;
  value.id = make_uuid_v7();
  value.transform = transform;
  value.contours = std::move(contours);
  if (!detail::assign_point_ids(static_cast<PathIntent&>(value)) || !valid_spline_3d(value)) return {};
  doc().append(doc().splines_3d_, value);
  if (!doc().attach(value.id, target)) {
    doc().pop_back(doc().splines_3d_);
    return {};
  }
  doc().mark_changed({value.id}, true);
  return value.id;
}

bool Spline3DFamily::replace(Spline3DIntent replacement) noexcept {
  const Uuid id = replacement.id;
  auto* found = doc().mutable_find<Spline3DIntent>(id);
  if (!found) return false;
  detail::reset_duplicated_point_ids(static_cast<const PathIntent&>(*found), static_cast<PathIntent&>(replacement));
  if (!detail::assign_point_ids(static_cast<PathIntent&>(replacement))) return false;
  replacement.point_selection_tags = found->point_selection_tags;
  prune_point_selection_tags(replacement);
  normalize_spline_3d_depth(replacement);
  if (!detail::same_hierarchy(replacement, static_cast<const Spline3DIntent*>(found)) ||
      !valid_spline_3d(replacement))
    return false;
  // Topology stays authored, as for a Path: a point track must still find its anchor.
  for (const auto& track : doc().base_animation_tracks())
    if (track.owner == id && track.property.starts_with(kPathPointAnimationPrefix) &&
        !spline_3d_point_animation_base(replacement, track.property))
      return false;
  *found = std::move(replacement);
  doc().mark_changed({id}, false);
  return true;
}

bool Spline3DFamily::replace_curve(const Uuid& id, PathIntent curve) noexcept {
  const auto* found = find(id);
  if (!found || curve.id != id) return false;
  Spline3DIntent replacement = *found;
  static_cast<PathIntent&>(replacement) = std::move(curve);
  follow_reversed_contours(*found, replacement);
  inherit_inserted_depth(*found, replacement);
  return replace(std::move(replacement));
}

bool Spline3DFamily::convert_path(const Uuid& source) noexcept {
  const Uuid id = source;
  const auto* path = doc().find_path(id);
  if (!path || !path->children.empty()) return false;
  if (path->parent && !doc().find_group(*path->parent)) return false;
  for (const auto& contour : path->contours)
    for (const auto& anchor : contour.anchors)
      if (anchor.binding) return false;
  Spline3DIntent spline;
  static_cast<PathIntent&>(spline) = *path;
  doc().erase_where(doc().paths_, [&](const PathIntent& item) { return item.id == id; });
  doc().append(doc().splines_3d_, std::move(spline));
  doc().mark_changed({id}, true);
  return true;
}

bool Spline3DFamily::flatten(const Uuid& source) noexcept {
  const Uuid id = source;
  const auto* spline = find(id);
  if (!spline) return false;
  PathIntent path = *spline;
  std::erase_if(doc().mutable_animation_tracks(), [&](const AnimationTrack& track) {
    return track.owner == id && track.property.starts_with(kPathPointAnimationPrefix) &&
        depth_field(point_field(track.property));
  });
  doc().erase_where(doc().splines_3d_, [&](const Spline3DIntent& item) { return item.id == id; });
  doc().append(doc().paths_, std::move(path));
  if (!doc().appearance.appearance_of(id))
    doc().appearance.add_default_appearance(
        id, StrokeIntent{make_uuid_v7(), StrokeIntent{}.color, 3.0, StrokeCap::round});
  doc().mark_changed({id}, true);
  return true;
}

bool Spline3DFamily::valid() const noexcept {
  return std::ranges::all_of(doc().splines_3d_.values(), [&](const Spline3DIntent& spline) {
    return valid_spline_3d(spline) && spline.children.empty() &&
        (!spline.parent || doc().find_group(*spline.parent));
  });
}

}  // namespace vecto::core
