// 3D Splines on the canvas (docs/features/splines-3d.md 6 and 7). A 3D Spline
// draws no artwork of its own, so the canvas shows its curve as a helper line
// through the editor camera, lets a click on the line select it, maps its points
// between local 3D and canvas world, and moves selected points with the 3D gizmo.
#include "product_canvas.hpp"

#include "vecto/core/animation_layers.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "vecto/core/spline_3d.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

// Readable on light and dark artwork alike; a selected spline also gets the
// selection orange underneath, like a Null's rig shape.
constexpr std::uint32_t kSplineLineColor = 0xFF5F8FC4;
constexpr double kSplineLineWidth = 1.5;
constexpr std::size_t kSplineLineSteps = 48;

}  // namespace

// How one 3D Spline's local space reaches the canvas. A spline that is a card goes
// through the editor camera; one outside every card draws flat, ignoring Z.
struct ProductCanvas::Spline3DCanvasMapping final {
  bool spatial{};
  core::CameraView view;
  core::SpatialMatrix world;             // spline local 3D -> artboard 3D
  core::AffineTransform board_to_world;  // artboard pixels -> canvas world
  core::AffineTransform flat;            // not spatial: local X and Y -> canvas world

  [[nodiscard]] std::optional<core::Point> map(core::SpatialPoint local) const noexcept {
    if (!spatial) return core::transform_point(flat, {local.x, local.y});
    const auto pixel = core::project_spatial_view_point(view, world.map(local));
    if (!pixel) return std::nullopt;
    return core::transform_point(board_to_world, *pixel);
  }

  // The local X and Y of the point under canvas-world `at` on the plane local Z = depth.
  [[nodiscard]] std::optional<core::Point> unmap(core::Point at, double depth) const noexcept {
    if (!spatial) {
      const auto to_local = core::inverse(flat);
      return to_local ? std::optional{core::transform_point(*to_local, at)} : std::nullopt;
    }
    const auto to_board = core::inverse(board_to_world);
    if (!to_board) return std::nullopt;
    const auto ideal = core::spatial_view_ideal_point(view, core::transform_point(*to_board, at));
    if (!ideal) return std::nullopt;
    core::SpatialMatrix lift;
    lift.m[11] = depth;
    const auto plane = view.project(core::compose(view.world_to_view, core::compose(world, lift)));
    const auto from_pixels = plane.inverted();
    return from_pixels ? from_pixels->map(*ideal) : std::nullopt;
  }
};

std::optional<ProductCanvas::Spline3DCanvasMapping> ProductCanvas::spline_3d_canvas_mapping(
    const core::Uuid& spline) const {
  const auto& document = editor_.session.displayed_document();
  if (!document.splines_3d.find(spline)) return std::nullopt;
  Spline3DCanvasMapping mapping;
  if (!core::spatial_inherited(document, spline)) {
    const auto flat = document.world_matrix(spline);
    if (!flat) return std::nullopt;
    mapping.flat = *flat;
    return mapping;
  }
  const auto* board = document.owning_artboard(spline);
  const auto view = board ? spatial_editor_view(board->id) : std::nullopt;
  const auto world = core::spatial_world(document, spline);
  if (!view || !world) return std::nullopt;
  mapping.spatial = true;
  mapping.view = *view;
  mapping.world = *world;
  mapping.board_to_world = core::affine_from(board->transform);
  return mapping;
}

std::optional<core::Point> ProductCanvas::map_spline_3d_point_to_world(
    const core::Uuid& spline, core::SpatialPoint local) const noexcept {
  const auto mapping = spline_3d_canvas_mapping(spline);
  return mapping ? mapping->map(local) : std::nullopt;
}

std::optional<core::Point> ProductCanvas::unmap_spline_3d_point_from_world(
    const core::Uuid& spline, core::Point world, double depth) const noexcept {
  const auto mapping = spline_3d_canvas_mapping(spline);
  return mapping ? mapping->unmap(world, depth) : std::nullopt;
}

double ProductCanvas::curve_component_depth(const core::Uuid& owner, const core::Uuid& anchor,
                                            core::PathComponent component) const noexcept {
  const auto* spline = editor_.session.displayed_document().splines_3d.find(owner);
  if (!spline) return 0.0;
  const auto depth = core::spline_3d_depth(*spline, anchor);
  if (component == core::PathComponent::incoming_handle) return depth.position + depth.incoming;
  if (component == core::PathComponent::outgoing_handle) return depth.position + depth.outgoing;
  return depth.position;
}

std::optional<core::Point> ProductCanvas::map_curve_point_to_world(
    const core::Uuid& owner, core::Point local, double depth) const noexcept {
  if (depth == 0.0) return map_parameter_point_to_world(owner, local);
  return map_spline_3d_point_to_world(owner, {local.x, local.y, depth});
}

std::optional<core::Point> ProductCanvas::unmap_curve_point_from_world(
    const core::Uuid& owner, core::Point world, double depth) const noexcept {
  if (depth == 0.0) return unmap_parameter_point_from_world(owner, world);
  return unmap_spline_3d_point_from_world(owner, world, depth);
}

bool ProductCanvas::curve_handle_present(const core::Uuid& owner, const core::PathAnchorIntent& anchor,
                                         core::PathComponent handle) const noexcept {
  const bool incoming = handle == core::PathComponent::incoming_handle;
  if (incoming ? anchor.incoming.has_value() : anchor.outgoing.has_value()) return true;
  const auto* spline = editor_.session.displayed_document().splines_3d.find(owner);
  if (!spline) return false;
  const auto depth = core::spline_3d_depth(*spline, anchor.id);
  return (incoming ? depth.incoming : depth.outgoing) != 0.0;
}

core::Point ProductCanvas::curve_handle_end(const core::PathAnchorIntent& anchor,
                                            core::PathComponent handle) noexcept {
  const auto vector = handle == core::PathComponent::incoming_handle ? anchor.incoming : anchor.outgoing;
  const auto offset = vector.value_or(core::Point{});
  return {anchor.position.x + offset.x, anchor.position.y + offset.y};
}

std::optional<ProductCanvas::CurveSegmentHit> ProductCanvas::nearest_curve_segment(
    const core::PathIntent& path, QPointF view) const {
  const auto projection = current_projection();
  const auto* spline = editor_.session.displayed_document().splines_3d.find(path.id);
  if (!spline) {
    // A Path: the nearest point on its plane under the pointer.
    const auto pointer_world = projection.view_to_world({view.x(), view.y()});
    const auto pointer_local = unmap_parameter_point_from_world(path.id, pointer_world);
    const auto nearest = pointer_local ? core::nearest_path_segment(path, *pointer_local) : std::nullopt;
    const auto world = nearest ? map_parameter_point_to_world(path.id, nearest->point) : std::nullopt;
    if (!world) return std::nullopt;
    return CurveSegmentHit{*nearest, *world, 0.0};
  }
  // A 3D Spline: the nearest point of the curve as the camera shows it, searched on screen,
  // because one screen point lies over different depths of a curve that leaves its plane.
  const auto mapping = spline_3d_canvas_mapping(path.id);
  if (!mapping) return std::nullopt;
  std::optional<CurveSegmentHit> best;
  double best_distance = std::numeric_limits<double>::infinity();
  for (const auto& contour : spline->contours) {
    const std::size_t count = contour.anchors.size();
    const std::size_t segments = contour.closed ? count : (count == 0 ? 0 : count - 1);
    for (std::size_t segment = 0; segment < segments && segment < contour.segments.size(); ++segment) {
      const auto from = core::spline_3d_anchor_points(*spline, contour.anchors[segment]);
      const auto to = core::spline_3d_anchor_points(*spline, contour.anchors[(segment + 1) % count]);
      const auto point_at = [&](double t) {
        const double u = 1.0 - t;
        const double a = u * u * u, b = 3.0 * u * u * t, c = 3.0 * u * t * t, d = t * t * t;
        return core::SpatialPoint{
            a * from.position.x + b * from.outgoing.x + c * to.incoming.x + d * to.position.x,
            a * from.position.y + b * from.outgoing.y + c * to.incoming.y + d * to.position.y,
            a * from.position.z + b * from.outgoing.z + c * to.incoming.z + d * to.position.z};
      };
      const auto distance_at = [&](double t) {
        const auto world = mapping->map(point_at(t));
        if (!world) return std::numeric_limits<double>::infinity();
        const auto shown = projection.world_to_view(*world);
        return std::hypot(shown.x - view.x(), shown.y - view.y());
      };
      // A coarse scan, then a ternary refinement around the closest sample.
      constexpr int kSamples = 48;
      double nearest_t = 0.0;
      double nearest_distance = distance_at(0.0);
      for (int sample = 1; sample <= kSamples; ++sample) {
        const double t = static_cast<double>(sample) / kSamples;
        const double distance = distance_at(t);
        if (distance < nearest_distance) {
          nearest_distance = distance;
          nearest_t = t;
        }
      }
      double low = std::max(0.0, nearest_t - 1.0 / kSamples);
      double high = std::min(1.0, nearest_t + 1.0 / kSamples);
      for (int step = 0; step < 30; ++step) {
        const double left = low + (high - low) / 3.0;
        const double right = high - (high - low) / 3.0;
        if (distance_at(left) < distance_at(right)) high = right;
        else low = left;
      }
      const double t = (low + high) / 2.0;
      const double distance = distance_at(t);
      if (!(distance < best_distance)) continue;
      const auto local = point_at(t);
      const auto world = mapping->map(local);
      if (!world) continue;
      best_distance = distance;
      best = CurveSegmentHit{{contour.id, contour.segments[segment], t, {local.x, local.y}, distance * distance},
                             *world, local.z};
    }
  }
  return best;
}

void ProductCanvas::append_spline_3d_shapes(
    std::vector<std::pair<core::Uuid, renderer::NullShapeOverlay>>& items) const {
  const auto& document = editor_.session.displayed_document();
  const auto& selection = editor_.session.selection().ordered;
  for (const auto& spline : document.splines_3d.all()) {
    if (!canvas_visible(document, spline.id)) continue;
    const auto mapping = spline_3d_canvas_mapping(spline.id);
    if (!mapping) continue;
    renderer::NullShapeOverlay shape;
    shape.color = kSplineLineColor;
    shape.line_width = kSplineLineWidth;
    shape.selected = std::ranges::find(selection, spline.id) != selection.end();
    for (const auto& line : core::spline_3d_polylines(spline, kSplineLineSteps)) {
      // A point the camera cannot draw (behind it, or outside the lens) breaks the line there.
      core::NullShapeContour piece;
      bool whole = true;
      const auto flush = [&] {
        if (piece.points.size() > 1) shape.contours.push_back(std::move(piece));
        piece = {};
      };
      for (const auto& point : line.points) {
        if (const auto mapped = mapping->map(point)) {
          piece.points.push_back(*mapped);
        } else {
          whole = false;
          flush();
        }
      }
      // A closed contour's last sample is its first point again.
      if (whole && line.closed && piece.points.size() > 2) {
        piece.points.pop_back();
        piece.closed = true;
      }
      flush();
    }
    if (!shape.contours.empty()) items.emplace_back(spline.id, std::move(shape));
  }
}

std::optional<ProductCanvas::SpatialMoveContext> ProductCanvas::spline_3d_point_move_context() const {
  if (!node_tool_active_ || !editor_.session.selection().primary) return std::nullopt;
  const auto& document = editor_.session.displayed_document();
  const core::Uuid owner = *editor_.session.selection().primary;
  const auto* spline = document.splines_3d.find(owner);
  if (!spline || !core::spatial_inherited(document, owner) ||
      document.effective_lock(owner, core::LockScope::transform))
    return std::nullopt;
  const auto mapping = spline_3d_canvas_mapping(owner);
  const auto* board = document.owning_artboard(owner);
  if (!mapping || !mapping->spatial || !board) return std::nullopt;

  const auto& selected = editor_.session.selected_path_components();
  const auto anchor_selected = [&](const core::Uuid& anchor) {
    return std::ranges::any_of(selected, [&](const core::PathComponentRef& component) {
      return component.owner == owner && component.anchor == anchor &&
          component.component == core::PathComponent::anchor;
    });
  };
  SpatialMoveContext context;
  core::SpatialPoint sum;
  for (const auto& component : selected) {
    if (component.owner != owner) continue;
    // A handle of a selected point moves with its point.
    if (component.component != core::PathComponent::anchor && anchor_selected(component.anchor)) continue;
    const auto contour = std::ranges::find(spline->contours, component.contour, &core::PathContourIntent::id);
    if (contour == spline->contours.end()) continue;
    const auto anchor = std::ranges::find(contour->anchors, component.anchor, &core::PathAnchorIntent::id);
    if (anchor == contour->anchors.end()) continue;
    const auto points = core::spline_3d_anchor_points(*spline, *anchor);
    const auto local = component.component == core::PathComponent::incoming_handle ? points.incoming
        : component.component == core::PathComponent::outgoing_handle ? points.outgoing
        : points.position;
    context.points.push_back({component, local});
    const auto placed = mapping->world.map(local);
    sum = {sum.x + placed.x, sum.y + placed.y, sum.z + placed.z};
  }
  if (context.points.empty()) return std::nullopt;
  const double count = static_cast<double>(context.points.size());
  context.view = {board->id, mapping->view};
  context.pivot = {sum.x / count, sum.y / count, sum.z / count};
  context.board_to_world = mapping->board_to_world;
  context.frame = spatial_gizmo_local_ ? core::spatial_local_frame(mapping->world) : core::kSpatialWorldFrame;
  context.points_world = mapping->world;
  return context;
}

void ProductCanvas::update_spline_3d_point_drag(core::SpatialPoint board_delta) {
  auto& drag = *spatial_move_drag_;
  if (!drag.started) {
    if (const auto refusal = core::selected_layer_base_write_refusal(editor_.session.document()); !refusal.empty()) {
      end_spatial_viewport_gesture({}, true);
      status_changed_(QString::fromStdString(refusal));
      return;
    }
    if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
    const auto begun = editor_.session.begin_transaction("Move Points in 3D");
    if (!begun.ok) {
      end_spatial_viewport_gesture({}, true);
      failed_(QString::fromStdString(begun.message));
      return;
    }
    drag.started = true;
  }
  // The gizmo reports an artboard-space offset; the points move by it in the spline's own space.
  const auto to_local = core::inverse(drag.context.points_world);
  if (!to_local) return;
  const auto origin = to_local->map({0.0, 0.0, 0.0});
  const auto moved = to_local->map(board_delta);
  const core::SpatialPoint local_delta{moved.x - origin.x, moved.y - origin.y, moved.z - origin.z};
  auto moves = drag.context.points;
  for (auto& move : moves) {
    move.local_position = {move.local_position.x + local_delta.x,
                           move.local_position.y + local_delta.y,
                           move.local_position.z + local_delta.z};
  }
  const auto result = editor_.paths.stream_spline_3d_points(moves);
  if (!result.ok) {
    end_spatial_viewport_gesture({}, true);
    failed_(QString::fromStdString(result.message));
    return;
  }
  submit_scene_and_overlays();
  changed_();
}

}  // namespace vecto::ui::windows
