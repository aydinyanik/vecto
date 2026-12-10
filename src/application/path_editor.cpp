#include "vecto/core/editor_core.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/path_point_binding.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "path_animation_edit.hpp"
#include "path_unround.hpp"
#include "path_delete_fit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) {
  return {true, std::move(message)};
}
ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

// A selected layer cannot hold path points, which is why the document refused the edit.
ActionResult path_edit_failure(const Document& document, std::string fallback) {
  auto refusal = selected_layer_base_write_refusal(document);
  return failure(refusal.empty() ? std::move(fallback) : std::move(refusal));
}

Point add(Point left, Point right) noexcept {
  return {left.x + right.x, left.y + right.y};
}
Point subtract(Point left, Point right) noexcept {
  return {left.x - right.x, left.y - right.y};
}
Point scale(Point value, double amount) noexcept {
  return {value.x * amount, value.y * amount};
}
Point lerp(Point first, Point second, double t) noexcept {
  return add(scale(first, 1.0 - t), scale(second, t));
}
double length(Point value) noexcept { return std::hypot(value.x, value.y); }
Point normalized(Point value, Point fallback = {1.0, 0.0}) noexcept {
  const double magnitude = length(value);
  return magnitude > 1.0e-12 ? scale(value, 1.0 / magnitude) : fallback;
}

bool live_corner_topology_valid(const PathIntent& path) {
  std::vector<Uuid> corners;
  for (const auto& contour : path.contours)
    for (const auto& anchor : contour.anchors)
      if (anchor.corner_radius) corners.push_back(anchor.id);
  if (corners.empty()) return true;
  const auto selection = analyze_live_corners(path, corners, false);
  return selection && selection->anchors.size() == corners.size();
}

PathContourIntent *find_contour(PathIntent &path, const Uuid &id) noexcept {
  const auto found =
      std::ranges::find(path.contours, id, &PathContourIntent::id);
  return found == path.contours.end() ? nullptr : &*found;
}

std::size_t anchor_index(const PathContourIntent &contour,
                         const Uuid &id) noexcept {
  const auto found =
      std::ranges::find(contour.anchors, id, &PathAnchorIntent::id);
  return found == contour.anchors.end()
             ? contour.anchors.size()
             : static_cast<std::size_t>(found - contour.anchors.begin());
}

void seed_handles(PathContourIntent &contour, std::size_t index) noexcept {
  auto &anchor = contour.anchors[index];
  if (anchor.incoming || anchor.outgoing || contour.anchors.size() < 2)
    return;
  const bool has_previous = contour.closed || index > 0;
  const bool has_next = contour.closed || index + 1 < contour.anchors.size();
  const Point previous =
      has_previous ? contour
                         .anchors[(index + contour.anchors.size() - 1) %
                                  contour.anchors.size()]
                         .position
                   : anchor.position;
  const Point next =
      has_next ? contour.anchors[(index + 1) % contour.anchors.size()].position
               : anchor.position;
  Point direction = has_previous && has_next ? subtract(next, previous)
                    : has_next ? subtract(next, anchor.position)
                               : subtract(anchor.position, previous);
  direction = normalized(direction);
  const double incoming_length =
      has_previous
          ? std::max(1.0, length(subtract(anchor.position, previous)) / 3.0)
          : std::max(1.0, length(subtract(next, anchor.position)) / 3.0);
  const double outgoing_length =
      has_next ? std::max(1.0, length(subtract(next, anchor.position)) / 3.0)
               : incoming_length;
  anchor.incoming = scale(direction, -incoming_length);
  anchor.outgoing = scale(direction, outgoing_length);
}

bool handles_are_linked(const PathAnchorIntent &anchor) noexcept {
  if (anchor.type != PathPointType::smooth &&
      anchor.type != PathPointType::symmetric)
    return false;
  if (!anchor.incoming || !anchor.outgoing)
    return true;
  const double incoming_length = length(*anchor.incoming);
  const double outgoing_length = length(*anchor.outgoing);
  if (incoming_length <= 1.0e-12 || outgoing_length <= 1.0e-12)
    return true;
  const Point incoming = scale(*anchor.incoming, 1.0 / incoming_length);
  const Point outgoing = scale(*anchor.outgoing, 1.0 / outgoing_length);
  const double cross = incoming.x * outgoing.y - incoming.y * outgoing.x;
  const double dot = incoming.x * outgoing.x + incoming.y * outgoing.y;
  return std::abs(cross) <= 1.0e-6 && dot < 0.0;
}

void align_handles(PathAnchorIntent &anchor, bool equal) noexcept {
  if (!anchor.incoming && !anchor.outgoing) {
    anchor.incoming = Point{-24.0, 0.0};
    anchor.outgoing = Point{24.0, 0.0};
  } else if (!anchor.incoming) {
    anchor.incoming =
        scale(normalized(*anchor.outgoing), -length(*anchor.outgoing));
  } else if (!anchor.outgoing) {
    anchor.outgoing =
        scale(normalized(*anchor.incoming), -length(*anchor.incoming));
  }
  const double incoming_length = length(*anchor.incoming);
  const double outgoing_length = length(*anchor.outgoing);
  Point direction = add(normalized(*anchor.outgoing),
                        scale(normalized(*anchor.incoming), -1.0));
  direction = normalized(direction, normalized(*anchor.outgoing));
  const double shared = (incoming_length + outgoing_length) * 0.5;
  anchor.incoming = scale(direction, -(equal ? shared : incoming_length));
  anchor.outgoing = scale(direction, equal ? shared : outgoing_length);
  anchor.type = equal ? PathPointType::symmetric : PathPointType::smooth;
}

bool add_after(PathContourIntent &contour, std::size_t index) {
  const std::size_t count = contour.anchors.size();
  if (count < 2 || (!contour.closed && index + 1 >= count))
    return false;
  const std::size_t next_index = (index + 1) % count;
  auto &start = contour.anchors[index];
  auto &end = contour.anchors[next_index];
  const Point p0 = start.position;
  const Point p1 = start.outgoing ? add(p0, *start.outgoing) : p0;
  const Point p3 = end.position;
  const Point p2 = end.incoming ? add(p3, *end.incoming) : p3;
  const Point q0 = lerp(p0, p1, 0.5);
  const Point q1 = lerp(p1, p2, 0.5);
  const Point q2 = lerp(p2, p3, 0.5);
  const Point r0 = lerp(q0, q1, 0.5);
  const Point r1 = lerp(q1, q2, 0.5);
  const Point midpoint = lerp(r0, r1, 0.5);
  const bool cubic = start.outgoing.has_value() || end.incoming.has_value();
  if (cubic) {
    start.outgoing = subtract(q0, p0);
    end.incoming = subtract(q2, p3);
  }
  PathAnchorIntent inserted{make_uuid_v7(), midpoint, std::nullopt,
                            std::nullopt, PathPointType::sharp};
  if (cubic) {
    inserted.incoming = subtract(r0, midpoint);
    inserted.outgoing = subtract(r1, midpoint);
    inserted.type = PathPointType::smooth;
  }
  contour.anchors.insert(contour.anchors.begin() +
                             static_cast<std::ptrdiff_t>(index + 1),
                         std::move(inserted));
  contour.segments.insert(contour.segments.begin() +
                              static_cast<std::ptrdiff_t>(index + 1),
                          make_uuid_v7());
  return true;
}

std::optional<std::pair<Point, Point>>
recover_subdivided_cubic(Point p0, Point q0, Point r0, Point midpoint, Point r1,
                         Point q2, Point p3) {
  const auto distance_squared = [](Point first, Point second) {
    const double x = first.x - second.x;
    const double y = first.y - second.y;
    return x * x + y * y;
  };
  const auto candidate = [&](double t) {
    const Point p1{p0.x + (q0.x - p0.x) / t, p0.y + (q0.y - p0.y) / t};
    const Point p2{p3.x + (q2.x - p3.x) / (1.0 - t),
                   p3.y + (q2.y - p3.y) / (1.0 - t)};
    const Point q1 = lerp(p1, p2, t);
    const Point expected_r0 = lerp(q0, q1, t);
    const Point expected_r1 = lerp(q1, q2, t);
    const Point expected_midpoint = lerp(expected_r0, expected_r1, t);
    return std::pair{distance_squared(r0, expected_r0) +
                         distance_squared(r1, expected_r1) +
                         distance_squared(midpoint, expected_midpoint),
                     std::pair{p1, p2}};
  };

  double left = 1.0e-5;
  double right = 1.0 - 1.0e-5;
  for (int iteration = 0; iteration < 80; ++iteration) {
    const double first = left + (right - left) / 3.0;
    const double second = right - (right - left) / 3.0;
    if (candidate(first).first <= candidate(second).first)
      right = second;
    else
      left = first;
  }
  const auto recovered = candidate((left + right) * 0.5);
  const double scale =
      std::max({1.0, length(subtract(p3, p0)), length(subtract(q0, p0)),
                length(subtract(q2, p3))});
  if (recovered.first > scale * scale * 1.0e-16)
    return std::nullopt;
  return recovered.second;
}

bool remove_anchor(PathContourIntent &contour, std::size_t index) {
  const std::size_t count = contour.anchors.size();
  if (index >= count)
    return false;
  if (count == 1) {
    contour.anchors.clear();
    contour.segments.clear();
    contour.closed = false;
    return true;
  }
  if (contour.closed && count == 2) {
    const std::size_t survivor = index == 0 ? 1 : 0;
    auto anchor = contour.anchors[survivor];
    contour.anchors = {std::move(anchor)};
    contour.segments.clear();
    contour.closed = false;
    return true;
  }
  if (!contour.closed && (index == 0 || index + 1 == count)) {
    if (index == 0) {
      contour.anchors.erase(contour.anchors.begin());
      contour.segments.erase(contour.segments.begin());
    } else {
      contour.anchors.pop_back();
      contour.segments.pop_back();
    }
    return true;
  }

  const auto old_anchors = contour.anchors;
  const auto old_segments = contour.segments;
  const std::size_t predecessor_index = (index + count - 1) % count;
  const std::size_t successor_index = (index + 1) % count;
  const Uuid predecessor = old_anchors[predecessor_index].id;
  const Uuid successor = old_anchors[successor_index].id;
  const auto &predecessor_anchor = old_anchors[predecessor_index];
  const auto &removed_anchor = old_anchors[index];
  const auto &successor_anchor = old_anchors[successor_index];
  const bool replacement_cubic = predecessor_anchor.outgoing.has_value() ||
                                 removed_anchor.incoming.has_value() ||
                                 removed_anchor.outgoing.has_value() ||
                                 successor_anchor.incoming.has_value();
  std::optional<std::pair<Point, Point>> replacement_controls;
  if (replacement_cubic && (removed_anchor.type == PathPointType::smooth ||
                            removed_anchor.type == PathPointType::symmetric)) {
    const Point p0 = predecessor_anchor.position;
    const Point left1 = predecessor_anchor.outgoing
                            ? add(p0, *predecessor_anchor.outgoing)
                            : p0;
    const Point left2 = removed_anchor.incoming ? add(removed_anchor.position,
                                                      *removed_anchor.incoming)
                                                : removed_anchor.position;
    const Point right1 = removed_anchor.outgoing ? add(removed_anchor.position,
                                                       *removed_anchor.outgoing)
                                                 : removed_anchor.position;
    const Point p3 = successor_anchor.position;
    const Point right2 =
        successor_anchor.incoming ? add(p3, *successor_anchor.incoming) : p3;
    if (predecessor_anchor.outgoing && removed_anchor.incoming &&
        removed_anchor.outgoing && successor_anchor.incoming)
      replacement_controls = recover_subdivided_cubic(
          p0, left1, left2, removed_anchor.position, right1, right2, p3);
    if (!replacement_controls)
      replacement_controls = fit_deleted_point_cubic(
          p0, left1, left2, removed_anchor.position, right1, right2, p3);
  }
  contour.anchors.erase(contour.anchors.begin() +
                        static_cast<std::ptrdiff_t>(index));
  auto predecessor_now =
      std::ranges::find(contour.anchors, predecessor, &PathAnchorIntent::id);
  auto successor_now =
      std::ranges::find(contour.anchors, successor, &PathAnchorIntent::id);
  if (replacement_controls) {
    const Point outgoing =
        subtract(replacement_controls->first, predecessor_now->position);
    const Point incoming =
        subtract(replacement_controls->second, successor_now->position);
    if (length(outgoing) <= 1.0e-10)
      predecessor_now->outgoing.reset();
    else
      predecessor_now->outgoing = outgoing;
    if (length(incoming) <= 1.0e-10)
      successor_now->incoming.reset();
    else
      successor_now->incoming = incoming;
  }
  if (!contour.closed) {
    contour.segments.erase(
        contour.segments.begin() + static_cast<std::ptrdiff_t>(index - 1),
        contour.segments.begin() + static_cast<std::ptrdiff_t>(index + 1));
    contour.segments.insert(contour.segments.begin() +
                                static_cast<std::ptrdiff_t>(index - 1),
                            make_uuid_v7());
    return true;
  }

  contour.segments.clear();
  for (std::size_t next = 0; next < contour.anchors.size(); ++next) {
    const auto &start = contour.anchors[next];
    const auto &end = contour.anchors[(next + 1) % contour.anchors.size()];
    if (start.id == predecessor && end.id == successor) {
      contour.segments.push_back(make_uuid_v7());
      continue;
    }
    const std::size_t old_start = anchor_index(
        PathContourIntent{{}, old_anchors, old_segments, true}, start.id);
    contour.segments.push_back(old_segments[old_start]);
  }
  return true;
}

bool open_at(PathContourIntent &contour, std::size_t index) {
  const std::size_t count = contour.anchors.size();
  if (!contour.closed || count < 2 || index >= count)
    return false;
  std::rotate(contour.anchors.begin(),
              contour.anchors.begin() + static_cast<std::ptrdiff_t>(index),
              contour.anchors.end());
  std::vector<Uuid> segments;
  segments.reserve(count - 1);
  for (std::size_t offset = 0; offset + 1 < count; ++offset)
    segments.push_back(contour.segments[(index + offset) % count]);
  contour.segments = std::move(segments);
  contour.closed = false;
  contour.anchors.front().incoming.reset();
  contour.anchors.back().outgoing.reset();
  return true;
}

bool reverse_contour(PathContourIntent &contour) {
  const std::size_t count = contour.anchors.size();
  if (count < 2)
    return false;
  const auto old_segments = contour.segments;
  std::reverse(contour.anchors.begin(), contour.anchors.end());
  for (auto &anchor : contour.anchors)
    std::swap(anchor.incoming, anchor.outgoing);
  contour.segments.clear();
  if (contour.closed) {
    for (std::size_t index = 0; index + 1 < count; ++index)
      contour.segments.push_back(old_segments[count - 2 - index]);
    contour.segments.push_back(old_segments.back());
  } else {
    contour.segments.assign(old_segments.rbegin(), old_segments.rend());
  }
  return true;
}

} // namespace

#include "path_animation_editor.inc"

ActionResult PathCommands::edit_path_node(const Uuid &owner, const Uuid &contour_id,
                                          const Uuid &anchor_id,
                                          PathNodeAction action) {
  return edit_path_nodes(owner, {{contour_id, anchor_id}}, action);
}

ActionResult PathCommands::edit_selected_path_nodes(PathNodeAction action) {
  const auto &primary = editor_.session.selection().primary;
  std::vector<std::pair<Uuid, Uuid>> nodes;
  for (const auto &component : editor_.session_.path_components)
    if (primary && component.owner == *primary && component.component == PathComponent::anchor)
      nodes.emplace_back(component.contour, component.anchor);
  if (nodes.empty())
    return failure("select points on a path");
  return edit_path_nodes(*primary, nodes, action);
}

// One node is strict; with several, nodes the action cannot change are skipped.
ActionResult PathCommands::edit_path_nodes(const Uuid &owner,
    const std::vector<std::pair<Uuid, Uuid>> &nodes, PathNodeAction action) {
  if (editor_.session_.transaction)
    return failure("finish the active drag before editing path topology");
  const auto *source = find_curve(editor_.session.evaluated_document(), owner);
  if (!source)
    return failure("editable path is unavailable");
  if (editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("path is locked");
  auto path = *source;
  const bool several = nodes.size() > 1;
  bool any_changed = false;
  std::unordered_set<Uuid> reversed;
  const bool restore_live = action == PathNodeAction::restore_live_corner;
  if (action == PathNodeAction::unround_corner || restore_live)
    any_changed = unround_path_corners(path, nodes, restore_live);
  else for (const auto &[contour_id, anchor_id] : nodes) {
    auto *contour = find_contour(path, contour_id);
    const std::size_t index = contour ? anchor_index(*contour, anchor_id) : 0;
    if (!contour || index >= contour->anchors.size()) {
      if (several) continue;  // removed by an earlier node's edit
      return failure(contour ? "selected node is unavailable" : "selected subpath is unavailable");
    }
    bool changed = true;
    auto &anchor = contour->anchors[index];
    if (anchor.corner_radius &&
        (action == PathNodeAction::smooth ||
         action == PathNodeAction::link_handles ||
         action == PathNodeAction::equal_handles ||
         action == PathNodeAction::open_at_selected ||
         action == PathNodeAction::delete_selected))
      return failure("remove or bake the live corner before this topology edit");
    switch (action) {
    case PathNodeAction::unround_corner:
    case PathNodeAction::restore_live_corner:
      break;  // Handled as endpoint pairs above.
    case PathNodeAction::sharp:
      anchor.incoming.reset();
      anchor.outgoing.reset();
      anchor.type = PathPointType::sharp;
      break;
    case PathNodeAction::smooth:
    case PathNodeAction::link_handles:
      seed_handles(*contour, index);
      align_handles(anchor, false);
      break;
    case PathNodeAction::break_handles:
      anchor.type = PathPointType::corner;
      break;
    case PathNodeAction::equal_handles:
      seed_handles(*contour, index);
      align_handles(anchor, true);
      break;
    case PathNodeAction::open_at_selected:
      changed = open_at(*contour, index);
      break;
    case PathNodeAction::reverse_subpath:
      changed = reversed.insert(contour_id).second && reverse_contour(*contour);
      break;
    case PathNodeAction::add_after_selected:
      changed = add_after(*contour, index);
      break;
    case PathNodeAction::delete_selected:
      changed = remove_anchor(*contour, index);
      break;
    case PathNodeAction::straighten_following_segment: {
      const std::size_t next = (index + 1) % contour->anchors.size();
      if (!contour->closed && next == 0) {
        changed = false;
        break;
      }
      // Only the selected outgoing and next incoming handles shape the
      // following segment; the incoming handle owns the preceding segment.
      anchor.outgoing.reset();
      contour->anchors[next].incoming.reset();
      anchor.type = anchor.incoming ? PathPointType::corner : PathPointType::sharp;
      break;
    }
    }
    if (!changed && !several)
      return failure("path operation is not available here");
    any_changed = any_changed || changed;
  }
  prune_point_selection_tags(path);
  if (!any_changed || !valid_path_intent(path) || !live_corner_topology_valid(path))
    return failure("path operation is not available here");
  const auto before = editor_.snapshot();
  if (!replace_animated_path(editor_.session_.document, editor_.session.evaluated_document(), std::move(path),
                             editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start,
                             editor_.timeline_.default_interpolation))
    return path_edit_failure(editor_.session_.document, "path operation failed");
  editor_.repair_selection();
  editor_.evaluate();
  editor_.push_history(restore_live ? "Restore Live Corner" : action == PathNodeAction::unround_corner ? "Unround Corner" :
                      several ? "Edit Path Nodes" : "Edit Path Node", before);
  return success();
}

ActionResult
PathCommands::stream_path_component(const Uuid &owner, const Uuid &contour_id,
                                    const Uuid &anchor_id, PathComponent component,
                                    Point local_position, bool temporarily_break, bool pull_out) {
  if (!editor_.session_.transaction)
    return failure("path component drag requires an active transaction");
  if (!is_finite(local_position.x) || !is_finite(local_position.y))
    return failure("path component position must be finite");
  const auto *source = find_curve(editor_.session.evaluated_document(), owner);
  if (!source)
    return failure("editable path is unavailable");
  if (editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("path is locked");
  auto path = *source;
  auto *contour = find_contour(path, contour_id);
  if (!contour)
    return failure("selected subpath is unavailable");
  const std::size_t index = anchor_index(*contour, anchor_id);
  if (index >= contour->anchors.size())
    return failure("selected node is unavailable");
  auto &anchor = contour->anchors[index];
  if (component == PathComponent::anchor) {
    anchor.position = local_position;
  } else {
    const Point moved = subtract(local_position, anchor.position);
    const bool incoming = component == PathComponent::incoming_handle;
    // Pulled-out handles replace the point's handles and mirror around it.
    if (pull_out) { anchor.type = PathPointType::symmetric; (incoming ? anchor.outgoing : anchor.incoming).reset(); temporarily_break = false; }
    const bool linked_before_drag = handles_are_linked(anchor);
    auto &target = incoming ? anchor.incoming : anchor.outgoing;
    auto &opposite = incoming ? anchor.outgoing : anchor.incoming;
    target = moved;
    if (temporarily_break)
      anchor.type = PathPointType::corner;
    if (!temporarily_break && linked_before_drag) {
      const double opposite_length =
          anchor.type == PathPointType::symmetric
              ? length(moved)
              : (opposite ? length(*opposite) : length(moved));
      opposite = scale(normalized(moved), -opposite_length);
    }
  }
  if (!live_corner_topology_valid(path) ||
       !replace_animated_path(editor_.session_.document, editor_.session.evaluated_document(), std::move(path),
                             editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start,
                             editor_.timeline_.default_interpolation))
    return path_edit_failure(editor_.session_.document, "path drag failed");
  editor_.evaluate();
  return success();
}

std::optional<LiveCornerSelection>
PathCommands::live_corner_selection(bool shared_limit) const {
  if (!editor_.session_.selection.primary || editor_.session_.selection.ordered.size() != 1)
    return std::nullopt;
  const auto* path = find_curve(editor_.session.evaluated_document(), *editor_.session_.selection.primary);
  if (!path || editor_.session_.document.effective_lock(path->id, LockScope::transform))
    return std::nullopt;
  std::vector<Uuid> anchors;
  for (const auto& component : editor_.session_.path_components) {
    if (component.owner == path->id &&
        component.component == PathComponent::anchor &&
        std::ranges::find(anchors, component.anchor) == anchors.end())
      anchors.push_back(component.anchor);
  }
  return analyze_live_corners(*path, anchors, shared_limit);
}

ActionResult PathCommands::stream_live_corner_radius(double radius,
                                                      bool shared_limit) {
  if (!editor_.session_.transaction)
    return failure("live corner edit requires an active transaction");
  if (!is_finite(radius) || radius < 0.0)
    return failure("live corner radius must be finite and non-negative");
  const auto selection = live_corner_selection(shared_limit);
  if (!selection || !editor_.session_.selection.primary)
    return failure("selection has no eligible cusp corners");
  const auto* source = find_curve(editor_.session.evaluated_document(), *editor_.session_.selection.primary);
  if (!source) return failure("editable path is unavailable");
  auto path = *source;
  if (!set_live_corner_radius(path, selection->anchors, radius, shared_limit))
    return failure("live corner limits could not be applied");
  if (!valid_path_intent(path))
    return failure("live corner result is invalid");
  if (!replace_animated_path(editor_.session_.document, editor_.session.evaluated_document(), std::move(path),
                             editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start,
                             editor_.timeline_.default_interpolation))
    return path_edit_failure(editor_.session_.document, "live corner document update failed");
  editor_.evaluate();
  return success();
}

ActionResult PathCommands::remove_selected_live_corners() {
  if (editor_.session_.transaction)
    return failure("finish the active edit before removing live corners");
  if (!editor_.session_.selection.primary)
    return failure("select one or more live corners");
  const auto* source = find_curve(editor_.session.evaluated_document(), *editor_.session_.selection.primary);
  if (!source || editor_.session_.document.effective_lock(source->id, LockScope::transform))
    return failure("editable path is unavailable or locked");
  std::unordered_set<std::string> selected;
  for (const auto& component : editor_.session_.path_components)
    if (component.owner == source->id &&
        component.component == PathComponent::anchor)
      selected.insert(component.anchor.text());
  if (selected.empty()) return failure("select one or more live corners");
  auto path = *source;
  bool changed{};
  for (auto& contour : path.contours) for (auto& anchor : contour.anchors) {
    if (selected.contains(anchor.id.text()) && anchor.corner_radius) {
      anchor.corner_radius.reset();
      changed = true;
    }
  }
  if (!changed) return failure("selection has no live corners");
  const auto before = editor_.snapshot();
  if (!replace_animated_path(editor_.session_.document, editor_.session.evaluated_document(), std::move(path),
                             editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start,
                             editor_.timeline_.default_interpolation))
    return path_edit_failure(editor_.session_.document, "live corner removal failed");
  editor_.evaluate();
  editor_.push_history("Remove Live Corners", before);
  return success();
}

ActionResult
PathCommands::stream_path_segment_bend(const Uuid &owner, const Uuid &contour_id,
                                       const Uuid &segment_id, double parameter,
                                       Point local_delta, bool temporarily_break) {
  if (!editor_.session_.transaction)
    return failure("segment bend requires an active transaction");
  if (!is_finite(parameter) || parameter <= 0.0 || parameter >= 1.0 ||
      !is_finite(local_delta.x) || !is_finite(local_delta.y))
    return failure("segment bend sample is invalid");
  const auto *source = find_curve(editor_.session.evaluated_document(), owner);
  if (!source)
    return failure("editable path is unavailable");
  if (editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("path is locked");
  auto path = *source;
  auto *contour = find_contour(path, contour_id);
  if (!contour)
    return failure("selected subpath is unavailable");
  const auto segment = std::ranges::find(contour->segments, segment_id);
  if (segment == contour->segments.end())
    return failure("selected segment is unavailable");
  const std::size_t index =
      static_cast<std::size_t>(segment - contour->segments.begin());
  const std::size_t next = (index + 1) % contour->anchors.size();
  if (!contour->closed && next == 0)
    return failure("selected segment has no endpoint");
  auto &start = contour->anchors[index];
  auto &end = contour->anchors[next];
  const Point chord = subtract(end.position, start.position);
  const bool start_linked_before_drag = handles_are_linked(start);
  const bool end_linked_before_drag = handles_are_linked(end);
  const bool promoted_start = !start.outgoing;
  const bool promoted_end = !end.incoming;
  if (promoted_start)
    start.outgoing = scale(chord, 1.0 / 3.0);
  if (promoted_end)
    end.incoming = scale(chord, -1.0 / 3.0);
  if (promoted_start && start.type == PathPointType::sharp)
    start.type = PathPointType::corner;
  if (promoted_end && end.type == PathPointType::sharp)
    end.type = PathPointType::corner;

  const double t = std::clamp(parameter, 1.0e-4, 1.0 - 1.0e-4);
  const double one_minus_t = 1.0 - t;
  const double start_weight = 3.0 * one_minus_t * one_minus_t * t;
  const double end_weight = 3.0 * one_minus_t * t * t;
  const double denominator =
      start_weight * start_weight + end_weight * end_weight;
  start.outgoing =
      add(*start.outgoing, scale(local_delta, start_weight / denominator));
  end.incoming =
      add(*end.incoming, scale(local_delta, end_weight / denominator));

  const auto preserve_opposite = [&](PathAnchorIntent &anchor,
                                     bool moved_outgoing,
                                     bool linked_before_drag) {
    if (temporarily_break || !linked_before_drag)
      return;
    const auto &moved = moved_outgoing ? anchor.outgoing : anchor.incoming;
    auto &opposite = moved_outgoing ? anchor.incoming : anchor.outgoing;
    if (!moved)
      return;
    const double opposite_length =
        anchor.type == PathPointType::symmetric
            ? length(*moved)
            : (opposite ? length(*opposite) : length(*moved));
    opposite = scale(normalized(*moved), -opposite_length);
  };
  preserve_opposite(start, true, start_linked_before_drag);
  preserve_opposite(end, false, end_linked_before_drag);
  if (temporarily_break) {
    start.type = PathPointType::corner;
    end.type = PathPointType::corner;
  }
  if (!valid_path_intent(path) || !live_corner_topology_valid(path) ||
       !replace_animated_path(editor_.session_.document, editor_.session.evaluated_document(), std::move(path),
                             editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start,
                             editor_.timeline_.default_interpolation))
    return path_edit_failure(editor_.session_.document, "segment bend failed");
  editor_.evaluate();
  return success();
}

ActionResult
PathCommands::stream_path_components(const std::vector<PathComponentMove> &moves,
                                     bool temporarily_break) {
  if (!editor_.session_.transaction)
    return failure("path component drag requires an active transaction");
  if (moves.empty())
    return failure("path component drag has no targets");
  const Uuid owner = moves.front().target.owner;
  if (!editor_.session_.selection.primary || owner != *editor_.session_.selection.primary)
    return failure("path components must belong to the primary editable path");
  if (std::ranges::any_of(moves, [&](const auto &move) {
        return move.target.owner != owner ||
               !is_finite(move.local_position.x) ||
               !is_finite(move.local_position.y);
      }))
    return failure(
        "path component positions must be finite and share one owner");
  const auto *source = find_curve(editor_.session.evaluated_document(), owner);
  if (!source)
    return failure("editable path is unavailable");
  if (editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("path is locked");
  auto path = *source;
  for (const auto &move : moves) {
    auto *contour = find_contour(path, move.target.contour);
    if (!contour)
      return failure("selected subpath is unavailable");
    const std::size_t index = anchor_index(*contour, move.target.anchor);
    if (index >= contour->anchors.size())
      return failure("selected node is unavailable");
    auto &anchor = contour->anchors[index];
    if (move.target.component == PathComponent::anchor) {
      anchor.position = move.local_position;
      continue;
    }
    const Point moved = subtract(move.local_position, anchor.position);
    const bool incoming =
        move.target.component == PathComponent::incoming_handle;
    const bool linked_before_drag = handles_are_linked(anchor);
    auto &target = incoming ? anchor.incoming : anchor.outgoing;
    auto &opposite = incoming ? anchor.outgoing : anchor.incoming;
    target = moved;
    if (temporarily_break)
      anchor.type = PathPointType::corner;
    if (!temporarily_break && linked_before_drag) {
      const double opposite_length =
          anchor.type == PathPointType::symmetric
              ? length(moved)
              : (opposite ? length(*opposite) : length(moved));
      opposite = scale(normalized(moved), -opposite_length);
    }
  }
  if (!live_corner_topology_valid(path) ||
       !replace_animated_path(editor_.session_.document, editor_.session.evaluated_document(), std::move(path),
                             editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start,
                             editor_.timeline_.default_interpolation))
    return path_edit_failure(editor_.session_.document, "path drag failed");
  editor_.evaluate();
  return success();
}

} // namespace vecto::core
