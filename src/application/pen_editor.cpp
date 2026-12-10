#include "vecto/core/editor_core.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "drawing_brush_attachment.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <unordered_set>
#include <unordered_map>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

Point add(Point left, Point right) noexcept { return {left.x + right.x, left.y + right.y}; }
Point subtract(Point left, Point right) noexcept { return {left.x - right.x, left.y - right.y}; }
Point scale(Point value, double amount) noexcept { return {value.x * amount, value.y * amount}; }
Point lerp(Point first, Point second, double t) noexcept {
  return add(scale(first, 1.0 - t), scale(second, t));
}

PathContourIntent* find_contour(PathIntent& path, const Uuid& id) noexcept {
  const auto found = std::ranges::find(path.contours, id, &PathContourIntent::id);
  return found == path.contours.end() ? nullptr : &*found;
}

const PathContourIntent* find_contour(const PathIntent& path, const Uuid& id) noexcept {
  const auto found = std::ranges::find(path.contours, id, &PathContourIntent::id);
  return found == path.contours.end() ? nullptr : &*found;
}

std::optional<Point> world_to_local(const Document& document, const Uuid& owner,
                                    Point world) noexcept {
  if (!is_finite(world.x) || !is_finite(world.y)) return std::nullopt;
  return perspective_world_to_local(document, owner, world);
}

void recenter_path_pivot(PathIntent& path) {
  const auto geometry = make_editable_path(path);
  Point center{};
  if (!geometry.elements.empty()) {
    center = {geometry.bounds.x + geometry.bounds.width * 0.5,
              geometry.bounds.y + geometry.bounds.height * 0.5};
  } else if (!path.contours.empty() && !path.contours.front().anchors.empty()) {
    center = path.contours.front().anchors.front().position;
  } else {
    return;
  }
  if (const auto recentered = decompose(affine_from(path.transform), center))
    path.transform = *recentered;
}

PathAnchorIntent authored_anchor(Point position, std::optional<Point> drag) {
  PathAnchorIntent result{make_uuid_v7(), position, std::nullopt, std::nullopt,
                          PathPointType::sharp};
  if (drag) {
    const Point outgoing = subtract(*drag, position);
    result.incoming = scale(outgoing, -1.0);
    result.outgoing = outgoing;
    result.type = PathPointType::symmetric;
  }
  return result;
}

}  // namespace

ActionResult PathCommands::activate_pen() {
  if (!editor_.session_.document_open) return failure("cannot activate Pen in a closed document");
  if (editor_.session_.transaction) return failure("finish the active edit before activating Pen");
  editor_.tools_.pencil_stroke.reset();
  editor_.tools_.pencil_active = false;
  editor_.tools_.pen_active = true;
  editor_.tools_.move_select_active = false;
  return success();
}

ActionResult PathCommands::deactivate_pen(bool keep_point_selection) {
  if (editor_.session_.transaction) return failure("finish the active Pen gesture first");
  editor_.tools_.pen_active = false;
  editor_.tools_.pen_session.reset();
  if (!keep_point_selection && !editor_.point_tags.active_point_selection_tag()) {
    editor_.session_.path_components.clear();
    editor_.session_.primary_path_component.reset();
  }
  editor_.tools_.move_select_active = true;
  return success();
}

ActionResult PathCommands::begin_pen_path(Point world_position,
                                          std::optional<Point> drag_world) {
  if (!editor_.tools_.pen_active) return failure("activate Pen before creating a path");
  if (!editor_.session_.document_open) return failure("cannot create a path in a closed document");
  if (editor_.session_.transaction) return failure("finish the active edit before creating a path");
  // With one 3D Spline selected the Pen draws into it instead of starting a Path.
  const auto& selected = editor_.session_.selection;
  if (selected.ordered.size() == 1 && selected.primary &&
      editor_.session_.document.splines_3d.find(*selected.primary))
    return begin_spline_3d_contour(*selected.primary, world_position, drag_world);
  auto target = editor_.perspective.drawing_target();
  Document candidate = editor_.session_.document;
  // On a Drawing Layer the shown cel may be created first; points map into its space.
  std::optional<AffineTransform> to_cel;
  DrawingLayerCommands::VectorCelSlot slot;
  if (target && target->parent && !editor_.perspective.drawing_plane()) {
    if (const auto prepared = editor_.drawing_layers.prepare_vector_target(candidate, *target, slot); !prepared.ok) return prepared;
    if (const auto parent = candidate.world_matrix(*target->parent)) to_cel = inverse(*parent);
  }
  const auto local_point = [&](Point world) {
    return to_cel ? std::optional<Point>{transform_point(*to_cel, world)} : editor_.perspective.drawing_local_point(world);
  };
  const auto position = local_point(world_position);
  const auto drag_local = drag_world ? local_point(*drag_world) : std::nullopt;
  if (!target || !position || (drag_world && !drag_local) || !is_finite(world_position.x) ||
      !is_finite(world_position.y) ||
      (drag_world && (!is_finite(drag_world->x) || !is_finite(drag_world->y))))
    return failure("Pen sample cannot be transformed into the active artboard");

  const Point local = *position;
  PathContourIntent contour;
  contour.id = make_uuid_v7();
  contour.anchors.push_back(authored_anchor(local, drag_local));
  const Uuid contour_id = contour.id;
  const Uuid anchor_id = contour.anchors.front().id;

  const auto before = editor_.snapshot();
  TransformIntent path_transform;
  path_transform.origin = local;
  path_transform.position = local;
  const Uuid owner = candidate.create_path(
      *target, path_transform,
      {std::move(contour)});
  if (owner.text().empty()) return failure("path creation target is unavailable");
  if (const auto placed = editor_.drawing_layers.place_vector_drawing(candidate, owner, slot); !placed.ok) return placed;
  if (editor_.tools_.drawing_brush && !attach_drawing_brush(candidate, owner, *editor_.tools_.drawing_brush))
    return failure("Pen brush creation failed atomically");
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = {owner};
  editor_.session_.selection.primary = owner;
  editor_.session_.selection.range_anchor = owner;
  editor_.session_.selected_effect.reset();
  editor_.tools_.pen_session = PenSession{owner, contour_id, anchor_id, false, true};
  editor_.session_.primary_path_component = PathComponentRef{owner, contour_id, anchor_id,
                                              PathComponent::anchor};
  editor_.session_.path_components = {*editor_.session_.primary_path_component};
  editor_.evaluate();
  editor_.push_history("Place Path Anchor", before);
  return success();
}

// Starts a new contour in 3D Spline `owner`. The Pen's working plane is the
// spline's local Z = 0 plane, so the point lands where the click meets that plane.
// The first point of an empty spline also becomes its pivot.
ActionResult PathCommands::begin_spline_3d_contour(const Uuid& owner, Point world_position,
                                                   std::optional<Point> drag_world) {
  const auto& document = editor_.session_.document;
  const auto* spline = document.splines_3d.find(owner);
  if (!spline) return failure("3D Spline is unavailable");
  if (document.effective_lock(owner, LockScope::transform)) return failure("3D Spline is locked");
  const auto local = world_to_local(document, owner, world_position);
  const auto drag_local = drag_world ? world_to_local(document, owner, *drag_world) : std::optional<Point>{};
  if (!local || (drag_world && !drag_local))
    return failure("Pen sample cannot be transformed into the 3D Spline's plane");

  PathContourIntent contour;
  contour.id = make_uuid_v7();
  contour.anchors.push_back(authored_anchor(*local, drag_local));
  const Uuid contour_id = contour.id;
  const Uuid anchor_id = contour.anchors.front().id;

  PathIntent curve = *spline;
  const bool first_point = std::ranges::all_of(curve.contours, [](const PathContourIntent& existing) {
    return existing.anchors.empty();
  });
  if (first_point && curve.transform.prefixes.empty()) {
    // Move the pivot onto the point without moving the object: the pivot's
    // position is where the old transform placed that point.
    const auto placed = spatial_matrix(curve.transform).map({local->x, local->y, 0.0});
    curve.transform.origin = *local;
    curve.transform.position = {placed.x, placed.y};
    curve.transform.spatial.position_z = placed.z;
  }
  curve.contours.push_back(std::move(contour));
  if (!valid_path_intent(curve)) return failure("anchor placement would create invalid topology");

  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_path(owner, std::move(curve)))
    return failure("anchor placement failed atomically");
  editor_.session_.selected_effect.reset();
  editor_.tools_.pen_session = PenSession{owner, contour_id, anchor_id, false, false};
  editor_.session_.primary_path_component = PathComponentRef{owner, contour_id, anchor_id, PathComponent::anchor};
  editor_.session_.path_components = {*editor_.session_.primary_path_component};
  editor_.evaluate();
  editor_.push_history("Place Path Anchor", before);
  return success();
}

ActionResult PathCommands::continue_pen_path(const Uuid& owner, const Uuid& contour_id,
                                             const Uuid& endpoint) {
  if (!editor_.tools_.pen_active) return failure("activate Pen before continuing a path");
  if (editor_.session_.transaction) return failure("finish the active edit before continuing a path");
  const auto* path = find_curve(editor_.session_.document, owner);
  const auto* contour = path ? find_contour(*path, contour_id) : nullptr;
  if (!contour || contour->closed || contour->anchors.empty())
    return failure("only an open path endpoint can be continued");
  const bool first = contour->anchors.front().id == endpoint;
  const bool last = contour->anchors.back().id == endpoint;
  if (!first && !last) return failure("continuation target is not an endpoint");
  if (editor_.session_.document.effective_lock(owner, LockScope::transform)) return failure("path is locked");
  editor_.session_.selection.ordered = {owner};
  editor_.session_.selection.primary = owner;
  editor_.session_.selection.range_anchor = owner;
  editor_.session_.selected_effect.reset();
  editor_.tools_.pen_session = PenSession{owner, contour_id, endpoint, first, false};
  editor_.session_.primary_path_component = PathComponentRef{owner, contour_id, endpoint,
                                              PathComponent::anchor};
  editor_.session_.path_components = {*editor_.session_.primary_path_component};
  return success();
}

ActionResult PathCommands::append_pen_anchor(Point world_position,
                                             std::optional<Point> drag_world) {
  if (!editor_.tools_.pen_active || !editor_.tools_.pen_session) return failure("there is no active Pen contour");
  if (editor_.session_.transaction) return failure("finish the active edit before placing an anchor");
  const auto* source = find_curve(editor_.session_.document, editor_.tools_.pen_session->owner);
  const auto local = source ? world_to_local(editor_.session_.document, source->id, world_position) : std::nullopt;
  const auto drag_local = drag_world && source
      ? world_to_local(editor_.session_.document, source->id, *drag_world) : std::optional<Point>{};
  if (!source || !local || (drag_world && !drag_local))
    return failure("Pen sample cannot be transformed into path-local space");
  auto path = *source;
  auto* contour = find_contour(path, editor_.tools_.pen_session->contour);
  if (!contour || contour->closed || contour->anchors.empty())
    return failure("active Pen contour is unavailable");
  const bool prepend = editor_.tools_.pen_session->prepend;
  if ((prepend && contour->anchors.front().id != editor_.tools_.pen_session->endpoint) ||
      (!prepend && contour->anchors.back().id != editor_.tools_.pen_session->endpoint))
    return failure("active Pen endpoint changed unexpectedly");

  PathAnchorIntent anchor = authored_anchor(*local, drag_local);
  const Uuid anchor_id = anchor.id;
  const Uuid segment_id = make_uuid_v7();
  if (prepend) {
    contour->anchors.insert(contour->anchors.begin(), std::move(anchor));
    contour->segments.insert(contour->segments.begin(), segment_id);
  } else {
    contour->anchors.push_back(std::move(anchor));
    contour->segments.push_back(segment_id);
  }
  if (editor_.tools_.pen_session->recenter_pivot) recenter_path_pivot(path);
  if (!valid_path_intent(path)) return failure("anchor placement would create invalid topology");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_path(source->id, std::move(path)))
    return failure("anchor placement failed atomically");
  editor_.tools_.pen_session->endpoint = anchor_id;
  editor_.session_.primary_path_component = PathComponentRef{source->id, editor_.tools_.pen_session->contour, anchor_id,
                                              PathComponent::anchor};
  editor_.session_.path_components = {*editor_.session_.primary_path_component};
  editor_.evaluate();
  editor_.push_history("Place Path Anchor", before);
  return success();
}

ActionResult PathCommands::finish_pen_path() {
  if (!editor_.tools_.pen_active) return failure("Pen is not active");
  editor_.tools_.pen_session.reset();
  return success();
}

ActionResult PathCommands::close_pen_path() {
  if (!editor_.tools_.pen_session) return failure("there is no active Pen contour");
  const auto result = close_path_contour(editor_.tools_.pen_session->owner, editor_.tools_.pen_session->contour);
  if (result.ok) editor_.tools_.pen_session.reset();
  return result;
}

ActionResult PathCommands::close_path_contour(const Uuid& owner, const Uuid& contour_id) {
  if (editor_.session_.transaction) return failure("finish the active edit before closing a path");
  const auto* source = find_curve(editor_.session_.document, owner);
  if (!source) return failure("editable path is unavailable");
  auto path = *source;
  auto* contour = find_contour(path, contour_id);
  if (!contour || contour->closed || contour->anchors.size() < 2)
    return failure("closing requires an open contour with at least two anchors");
  contour->closed = true;
  contour->segments.push_back(make_uuid_v7());
  if (!valid_path_intent(path)) return failure("closing would create invalid topology");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_path(owner, std::move(path))) return failure("close path failed");
  editor_.evaluate();
  editor_.push_history("Close Path", before);
  return success();
}

ActionResult PathCommands::open_path_contour(const Uuid& owner, const Uuid& contour_id) {
  if (editor_.session_.transaction) return failure("finish the active edit before opening a path");
  const auto* source = find_curve(editor_.session_.document, owner);
  if (!source) return failure("editable path is unavailable");
  auto path = *source;
  auto* contour = find_contour(path, contour_id);
  if (!contour || !contour->closed || contour->segments.empty())
    return failure("contour is already open");
  contour->closed = false;
  contour->segments.pop_back();
  if (!valid_path_intent(path)) return failure("opening would create invalid topology");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_path(owner, std::move(path))) return failure("open path failed");
  editor_.evaluate();
  editor_.push_history("Open Path", before);
  return success();
}

ActionResult PathCommands::insert_path_anchor(const Uuid& owner, const Uuid& contour_id,
                                              const Uuid& segment, double parameter) {
  if (editor_.session_.transaction) return failure("finish the active edit before inserting an anchor");
  if (!is_finite(parameter) || parameter <= 0.0 || parameter >= 1.0)
    return failure("insert parameter must be strictly between zero and one");
  const auto* source = find_curve(editor_.session_.document, owner);
  if (!source) return failure("editable path is unavailable");
  auto path = *source;
  auto* contour = find_contour(path, contour_id);
  if (!contour) return failure("selected contour is unavailable");
  const auto found = std::ranges::find(contour->segments, segment);
  if (found == contour->segments.end()) return failure("selected segment is unavailable");
  const std::size_t index = static_cast<std::size_t>(found - contour->segments.begin());
  const std::size_t next = (index + 1) % contour->anchors.size();
  auto& start = contour->anchors[index];
  auto& end = contour->anchors[next];
  const Point p0 = start.position;
  const Point p1 = start.outgoing ? add(p0, *start.outgoing) : p0;
  const Point p3 = end.position;
  const Point p2 = end.incoming ? add(p3, *end.incoming) : p3;
  const Point q0 = lerp(p0, p1, parameter);
  const Point q1 = lerp(p1, p2, parameter);
  const Point q2 = lerp(p2, p3, parameter);
  const Point r0 = lerp(q0, q1, parameter);
  const Point r1 = lerp(q1, q2, parameter);
  const Point point = lerp(r0, r1, parameter);
  const bool cubic = start.outgoing.has_value() || end.incoming.has_value();
  if (cubic) {
    start.outgoing = subtract(q0, p0);
    end.incoming = subtract(q2, p3);
  }
  PathAnchorIntent inserted{make_uuid_v7(), point, std::nullopt, std::nullopt,
                            PathPointType::sharp};
  if (cubic) {
    inserted.incoming = subtract(r0, point);
    inserted.outgoing = subtract(r1, point);
    inserted.type = PathPointType::smooth;
  }
  const Uuid inserted_id = inserted.id;
  contour->anchors.insert(contour->anchors.begin() + static_cast<std::ptrdiff_t>(index + 1),
                          std::move(inserted));
  // The original ID remains on the first split segment in contour direction.
  contour->segments.insert(contour->segments.begin() + static_cast<std::ptrdiff_t>(index + 1),
                           make_uuid_v7());
  if (!valid_path_intent(path)) return failure("insert would create invalid topology");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.replace_path(owner, std::move(path))) return failure("insert failed");
  editor_.session_.primary_path_component = PathComponentRef{owner, contour_id, inserted_id,
                                              PathComponent::anchor};
  editor_.session_.path_components = {*editor_.session_.primary_path_component};
  editor_.evaluate();
  editor_.push_history("Insert Path Anchor", before);
  return success();
}

ActionResult PathCommands::replace_path_selection(std::vector<PathComponentRef> components) {
  if (editor_.session_.transaction) return failure("Finish the current gesture before selecting points");
  const auto owner = editor_.session_.selection.primary;
  const auto* path = owner ? find_curve(editor_.session_.document, *owner) : nullptr;
  if (!path) return failure("Select an editable Curve");
  std::unordered_map<Uuid, Uuid> anchors;
  for (const auto& contour : path->contours)
    for (const auto& anchor : contour.anchors) anchors.emplace(anchor.id, contour.id);
  std::unordered_set<Uuid> unique;
  for (const auto& component : components) {
    const auto found = anchors.find(component.anchor);
    if (component.owner != *owner || component.component != PathComponent::anchor ||
        found == anchors.end() || found->second != component.contour || !unique.insert(component.anchor).second)
      return failure("Selection must contain unique anchors on the current Curve");
  }
  if (editor_.point_tags.point_tag_editing()) {
    std::vector<Uuid> ids;
    for (const auto& component : components) ids.push_back(component.anchor);
    return editor_.point_tags.edit_point_tag_members(PointMembershipAction::replace, ids);
  }
  editor_.session_.path_components = std::move(components);
  editor_.session_.primary_path_component = editor_.session_.path_components.empty() ? std::nullopt
      : std::optional<PathComponentRef>{editor_.session_.path_components.back()};
  return success();
}

ActionResult PathCommands::select_path_component(std::optional<PathComponentRef> component,
                                                 SelectionGesture gesture) {
  if (editor_.point_tags.point_tag_editing()) {
    if (!component) return editor_.point_tags.edit_point_tag_members(PointMembershipAction::clear);
    if (!editor_.session_.selection.primary || component->owner != *editor_.session_.selection.primary ||
        component->component != PathComponent::anchor)
      return failure("Selection tags contain anchors only");
    const std::array anchors{component->anchor};
    return editor_.point_tags.edit_point_tag_members(gesture == SelectionGesture::toggle
        ? PointMembershipAction::subtract : gesture == SelectionGesture::add
        ? PointMembershipAction::add : PointMembershipAction::replace, anchors);
  }
  if (!component) {
    editor_.session_.path_components.clear();
    editor_.session_.primary_path_component.reset();
    return success();
  }
  if (!editor_.session_.selection.primary || component->owner != *editor_.session_.selection.primary ||
      !find_curve(editor_.session_.document, component->owner))
    return failure("path components must belong to the primary editable path");
  const auto existing = std::ranges::find(editor_.session_.path_components, *component);
  if (gesture == SelectionGesture::toggle && existing != editor_.session_.path_components.end()) {
    editor_.session_.path_components.erase(existing);
    editor_.session_.primary_path_component = editor_.session_.path_components.empty()
        ? std::nullopt : std::optional<PathComponentRef>{editor_.session_.path_components.back()};
    return success();
  }
  editor_.session_.primary_path_component = *component;
  if (gesture == SelectionGesture::replace) editor_.session_.path_components = {*component};
  else if (existing == editor_.session_.path_components.end()) editor_.session_.path_components.push_back(*component);
  editor_.repair_selection();
  if (!editor_.session_.primary_path_component) return failure("path component is unavailable");
  return success();
}

}  // namespace vecto::core
