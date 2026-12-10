#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

std::uint32_t display_argb(const core::Color& color) {
  const auto srgb = core::color_in_space(color, core::ColorSpace::srgb);
  const auto byte = [](double v) { return std::uint32_t(std::lround(std::clamp(v, 0.0, 1.0) * 255)); };
  return byte(srgb.alpha) << 24 | byte(srgb.red) << 16 | byte(srgb.green) << 8 | byte(srgb.blue);
}

double segment_distance(core::Point p, core::Point a, core::Point b) {
  const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
  const double t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0) : 0.0;
  return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

bool inside(const std::vector<core::Point>& polygon, core::Point p) {
  bool in = false;
  for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
    const auto& a = polygon[i];
    const auto& b = polygon[j];
    if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
  }
  return in;
}

}  // namespace

std::vector<std::pair<core::Uuid, renderer::NullShapeOverlay>> ProductCanvas::null_shape_items() const {
  std::vector<std::pair<core::Uuid, renderer::NullShapeOverlay>> items;
  // A 3D Spline's curve is the object itself, so it shows whatever View › Helpers says.
  append_spline_3d_shapes(items);
  if (!helpers_visible_) return items;
  const auto& document = editor_.session.displayed_document();
  const auto& selection = editor_.session.selection().ordered;
  // Every visible hierarchy node has a manipulation proxy carrying the evaluated
  // world matrix its artwork draws with.
  for (const auto& proxy : editor_.frame.scene().manipulation_proxies) {
    const auto* display = core::null_display_of(document, proxy.owner);
    if (!display || display->shape == core::NullShape::none || !canvas_visible(document, proxy.owner)) continue;
    const auto* transform = document.transform_of(proxy.owner);
    if (!transform) continue;
    renderer::NullShapeOverlay shape;
    shape.contours = core::null_shape_contours(*display, transform->origin,
                                               core::null_display_value(document, proxy.owner).value_or(0));
    for (auto& contour : shape.contours)
      for (auto& point : contour.points) point = core::transform_point(proxy.world_matrix, point);
    shape.color = display_argb(display->color);
    shape.line_width = display->line_width;
    shape.selected = std::ranges::find(selection, proxy.owner) != selection.end();
    items.emplace_back(proxy.owner, std::move(shape));
  }
  return items;
}

bool ProductCanvas::begin_null_control_drag(QPointF view) {
  if (!helpers_visible_) return false;
  const auto& document = editor_.session.displayed_document();
  const auto projection = current_projection();
  const core::Point mouse{view.x(), view.y()};
  for (auto it = editor_.frame.scene().manipulation_proxies.rbegin();
       it != editor_.frame.scene().manipulation_proxies.rend(); ++it) {
    const auto* display = core::null_display_of(document, it->owner);
    const auto* transform = display ? document.transform_of(it->owner) : nullptr;
    if (!transform || !core::null_control_shape(display->shape) || !canvas_visible(document, it->owner)) continue;
    const auto handle = core::null_control_handle(*display, transform->origin);
    const auto center = projection.world_to_view(core::transform_point(it->world_matrix, handle));
    const auto rim = projection.world_to_view(core::transform_point(it->world_matrix,
        {handle.x + core::null_control_handle_radius(*display), handle.y}));
    const double reach = std::max(8.0, std::hypot(rim.x - center.x, rim.y - center.y) + 2);
    if (std::hypot(mouse.x - center.x, mouse.y - center.y) > reach) continue;
    const auto inverse = core::inverse(it->world_matrix);
    if (!inverse) return false;  // Like the Null's other rig-shape edits, a transform lock allows this.
    // Grab without a jump: keep the press point's offset from the handle center.
    const auto grab = core::transform_point(*inverse, projection.view_to_world(mouse));
    RigDrag drag;
    drag.id = it->owner;
    drag.parent_inverse = *inverse;
    drag.pivot = transform->origin;
    drag.offset = {handle.x - grab.x, handle.y - grab.y};
    drag.control = *display;
    if (!editor_.session.set_selection(it->owner).ok) return false;
    if (const auto result = editor_.session.begin_transaction("Drag Control"); !result.ok) {
      status_changed_(QString::fromStdString(result.message));
      return true;
    }
    rig_drag_ = drag;
    grabMouse();
    submit_scene(); changed_();
    return true;
  }
  return false;
}

std::optional<core::Uuid> ProductCanvas::null_shape_at(QPointF view) const {
  const auto items = null_shape_items();
  const auto projection = current_projection();
  const core::Point mouse{view.x(), view.y()};
  const auto world = projection.view_to_world(mouse);
  for (auto it = items.rbegin(); it != items.rend(); ++it) {
    const double reach = std::max(6.0, it->second.line_width * 0.5 + 3);
    for (const auto& contour : it->second.contours) {
      const auto& points = contour.points;
      if ((contour.filled || contour.solid) && points.size() > 2 && inside(points, world)) return it->first;
      for (std::size_t i = 1; i < points.size() + (contour.closed ? 1 : 0); ++i)
        if (segment_distance(mouse, projection.world_to_view(points[i - 1]),
                             projection.world_to_view(points[i % points.size()])) <= reach)
          return it->first;
    }
  }
  return std::nullopt;
}

}  // namespace vecto::ui::windows
