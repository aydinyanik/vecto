#include "product_canvas.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

bool ProductCanvas::begin_path_gradient_stop_drag(QPointF view) {
  const auto overlay = current_renderer_overlay();
  if (!overlay || !overlay->show_path_gradient || !editor_.session.selection().primary)
    return false;
  const auto projection = current_projection();
  const renderer::PathGradientStopOverlay* hit{};
  for (auto candidate = overlay->path_gradient_stops.rbegin();
       candidate != overlay->path_gradient_stops.rend(); ++candidate) {
    const auto point = projection.world_to_view(candidate->world);
    if (std::hypot(point.x - view.x(), point.y - view.y()) <= 10.0) {
      hit = &*candidate; break;
    }
  }
  if (!hit) return false;
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  for (const auto& draw : editor_.frame.scene().items) {
    if (draw.owner != *editor_.session.selection().primary &&
        draw.source != *editor_.session.selection().primary) continue;
    const auto claim = [&](const core::EvaluatedAppearanceEntry& entry)
        -> std::optional<core::PathGradientStopSelection> {
      if (!entry.path_length_material ||
          std::ranges::find(entry.path_length_material->stops, hit->stop,
                            &core::GradientStop::id) ==
              entry.path_length_material->stops.end()) return std::nullopt;
      const core::AppearanceTarget target = entry.tag
          ? core::AppearanceTarget{core::AppearanceOwnerKind::style_definition,
                                   entry.definition}
          : core::AppearanceTarget{core::AppearanceOwnerKind::base,
                                   *editor_.session.selection().primary};
      return core::PathGradientStopSelection{{target, entry.entry}, hit->stop};
    };
    for (const auto& entry : draw.appearance_program) {
      if (const auto selected = claim(entry)) {
        if (!editor_.session.begin_transaction("Move Path Length Stop").ok) return false;
        path_gradient_drag_ = PathGradientStopDrag{*selected, draw.owner};
        grabMouse(); return true;
      }
    }
    for (const auto& style : draw.style_program) for (const auto& entry : style.entries) {
      if (const auto selected = claim(entry)) {
        if (!editor_.session.begin_transaction("Move Path Length Stop").ok) return false;
        path_gradient_drag_ = PathGradientStopDrag{*selected, draw.owner};
        grabMouse(); return true;
      }
    }
  }
  return false;
}

void ProductCanvas::update_path_gradient_stop_drag(QPointF view) {
  if (!path_gradient_drag_) return;
  const core::DrawItem* draw{};
  const core::EvaluatedAppearanceEntry* gradient{};
  for (const auto& candidate : editor_.frame.scene().items) {
    if (candidate.owner != path_gradient_drag_->draw_owner) continue;
    const auto find = [&](const auto& entries) {
      for (const auto& entry : entries) if (
          entry.entry == path_gradient_drag_->selection.appearance.entry &&
          entry.path_length_material && entry.path_length_table) return &entry;
      return static_cast<const core::EvaluatedAppearanceEntry*>(nullptr);
    };
    gradient = find(candidate.appearance_program);
    if (!gradient) for (const auto& style : candidate.style_program) {
      gradient = find(style.entries); if (gradient) break;
    }
    if (gradient) { draw = &candidate; break; }
  }
  if (!draw || !gradient || gradient->path_length_table->contours.empty()) return;
  const auto projection = current_projection();
  const auto pointer_world = snap_handle_world(
      projection.view_to_world({view.x(), view.y()}),
      QGuiApplication::keyboardModifiers());
  constexpr std::size_t samples = 256;
  double closest = std::numeric_limits<double>::infinity();
  double closest_u{};
  auto previous = core::transform_point(draw->world_matrix,
      geometry::path_coordinate_at(*gradient->path_length_table, 0, 0.0).point);
  for (std::size_t index = 1; index <= samples; ++index) {
    const double u = static_cast<double>(index) / samples;
    const auto current = core::transform_point(draw->world_matrix,
        geometry::path_coordinate_at(*gradient->path_length_table, 0, u).point);
    const core::Point edge{current.x - previous.x, current.y - previous.y};
    const core::Point relative{pointer_world.x - previous.x, pointer_world.y - previous.y};
    const double length_squared = edge.x * edge.x + edge.y * edge.y;
    const double t = length_squared > 0.0
        ? std::clamp((relative.x * edge.x + relative.y * edge.y) / length_squared,
                     0.0, 1.0) : 0.0;
    const core::Point nearest{previous.x + edge.x * t, previous.y + edge.y * t};
    const double distance = std::hypot(pointer_world.x - nearest.x,
                                       pointer_world.y - nearest.y);
    if (distance < closest) {
      closest = distance;
      closest_u = (static_cast<double>(index - 1) + t) / samples;
    }
    previous = current;
  }
  const double offset = gradient->path_length_material->reverse
      ? 1.0 - closest_u : closest_u;
  if (editor_.appearance.move_path_gradient_stops({path_gradient_drag_->selection}, offset).ok)
    submit_scene();
}

void ProductCanvas::finish_path_gradient_stop_drag(QPointF view) {
  if (!path_gradient_drag_) return;
  update_path_gradient_stop_drag(view);
  active_snap_.reset();
  path_gradient_drag_.reset();
  (void)editor_.session.commit_transaction();
  submit_scene_and_overlays(); changed_();
}

void ProductCanvas::cancel_path_gradient_stop_drag() {
  if (!path_gradient_drag_) return;
  active_snap_.reset();
  path_gradient_drag_.reset();
  (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays();
}

}  // namespace vecto::ui::windows
