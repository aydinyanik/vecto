// Point selection of a Gaussian Splat on the canvas (gaussian-splats.md section 12): with the Pixel
// Select tool and one Gaussian Splat selected, its Rectangle, Ellipse, Lasso and Polygon select the
// points drawn inside them (Shift adds, Alt subtracts, Shift+Alt intersects, as for pixels),
// Delete removes them and the overlay marks them.
#include "product_canvas.hpp"

#include "vecto/core/editor_services.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "vecto/core/splat_point_commands.hpp"
#include "vecto/core/work_pool.hpp"

#include <QtGui/QKeyEvent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <numbers>
#include <vector>

namespace vecto::ui::windows {
namespace {

// The overlay marks at most this many of the selected points, evenly thinned: enough to read the
// selected region, and a bounded cost per overlay however many points are selected.
constexpr std::size_t kOverlayPoints = 16000;
constexpr std::size_t kBlock = 65536;
// As for the pixel marquees: a drag that stays inside this many logical pixels is a click.
constexpr double kClickTolerance = 4.0;
// A Polygon closes when a click lands this close to its first point (logical pixels).
constexpr double kCloseDistance = 7.0;

using Shape = core::PixelSelectionShape;

// Whether the object's Crop draws the point at `centre` (object space).
bool cropped_away(const core::GaussianSplatIntent& settings, const std::array<float, 3>& centre) {
  if (!settings.crop) return false;
  bool inside = true;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    inside = inside && std::abs(double(centre[axis]) - settings.crop_center[axis]) <= 0.5 * settings.crop_size[axis];
  }
  return inside == settings.invert_crop;
}

// The outline the gesture has drawn, in world space.
std::vector<core::Point> gesture_outline(Shape shape, const std::vector<core::Point>& points) {
  if (shape != Shape::rectangle && shape != Shape::ellipse) return points;
  if (points.size() < 2) return {};
  const auto a = points[0];
  const auto b = points[1];
  if (shape == Shape::rectangle) return {a, {b.x, a.y}, b, {a.x, b.y}, a};
  std::vector<core::Point> outline;
  for (int step = 0; step <= 96; ++step) {
    const double angle = step * 2 * std::numbers::pi / 96;
    outline.push_back({(a.x + b.x) / 2 + std::cos(angle) * (b.x - a.x) / 2,
                       (a.y + b.y) / 2 + std::sin(angle) * (b.y - a.y) / 2});
  }
  return outline;
}

// Even-odd containment in a closed outline.
bool inside_outline(const std::vector<core::Point>& outline, core::Point point) {
  bool inside = false;
  for (std::size_t at = 0, previous = outline.size() - 1; at < outline.size(); previous = at++) {
    const auto& a = outline[at];
    const auto& b = outline[previous];
    if ((a.y > point.y) != (b.y > point.y) && point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x) {
      inside = !inside;
    }
  }
  return inside;
}

}  // namespace

std::optional<core::Uuid> ProductCanvas::splat_point_focus() const {
  if (!pixel_selection_tool_active_) return std::nullopt;
  const auto& selection = editor_.session.selection();
  if (!selection.primary || selection.ordered.size() != 1) return std::nullopt;
  const auto* image = editor_.session.displayed_document().raster.find_image(*selection.primary);
  if (!image || !image->splat || !image->splat_source) return std::nullopt;
  return selection.primary;
}

bool ProductCanvas::splat_point_pointer(QPointF view, Qt::KeyboardModifiers modifiers, int phase,
                                        Qt::MouseButton button) {
  if (!splat_point_focus()) {
    splat_gesture_.reset();
    return false;
  }
  pointer_view_ = view;
  const auto world = current_projection().view_to_world({view.x(), view.y()});

  // Right-click closes a Polygon of three points or more, as for pixels.
  if (button == Qt::RightButton && phase == 0) {
    if (splat_gesture_ && splat_gesture_->shape == Shape::polygon && splat_gesture_->points.size() >= 3) {
      finish_splat_point_gesture();
    }
    return true;
  }
  if (button != Qt::LeftButton && phase != 1) return true;

  if (phase == 0) {
    if (!splat_gesture_) {
      // Shift/Alt held at the press set the combination; otherwise the bar's choice.
      const bool shift = modifiers.testFlag(Qt::ShiftModifier);
      const bool alt = modifiers.testFlag(Qt::AltModifier);
      SplatPointGesture gesture;
      gesture.shape = splat_point_shape(pixel_options_.shape);
      gesture.combine = shift && alt ? core::PixelSelectionCombine::intersect
                        : shift      ? core::PixelSelectionCombine::add
                        : alt        ? core::PixelSelectionCombine::subtract
                                     : pixel_options_.combine;
      gesture.press_view = view;
      splat_gesture_ = std::move(gesture);
    }
    auto& gesture = *splat_gesture_;
    gesture.last_view = view;
    if (gesture.shape == Shape::polygon) {
      if (gesture.points.size() >= 3) {
        const auto first = current_projection().world_to_view(gesture.points.front());
        if (std::hypot(first.x - view.x(), first.y - view.y()) < kCloseDistance) {
          finish_splat_point_gesture();
          return true;
        }
      }
      gesture.points.push_back(world);
      update_overlays();
      return true;
    }
    gesture.points = {world};
    if (gesture.shape != Shape::lasso) gesture.points.push_back(world);
    gesture.dragging = true;
    grabMouse();
    update_overlays();
    return true;
  }

  if (!splat_gesture_) return true;
  auto& gesture = *splat_gesture_;
  if (gesture.shape == Shape::polygon) {
    // A double-click closes it; otherwise the rubber band follows the pointer.
    if (phase == 3 && gesture.points.size() >= 3) {
      finish_splat_point_gesture();
    } else {
      update_overlays();
    }
    return true;
  }
  if (!gesture.dragging) return true;

  const double moved = std::max(std::abs(view.x() - gesture.press_view.x()),
                                std::abs(view.y() - gesture.press_view.y()));
  gesture.past_click_tolerance = gesture.past_click_tolerance || moved >= kClickTolerance;
  if (gesture.shape == Shape::lasso) {
    const auto step = view - gesture.last_view;
    if (std::hypot(step.x(), step.y()) >= 1.0 && gesture.points.size() < 65536) {
      gesture.points.push_back(world);
      gesture.last_view = view;
    }
  } else {
    gesture.points[1] = world;
  }
  if (phase == 2) {
    finish_splat_point_gesture();
    return true;
  }
  update_overlays();
  return true;
}

bool ProductCanvas::splat_point_key(QKeyEvent* event) {
  const auto owner = splat_point_focus();
  if (!owner) return false;
  const auto key = event->key();
  const bool ctrl = event->modifiers().testFlag(Qt::ControlModifier);
  const bool handled = key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter ||
                       key == Qt::Key_Delete || key == Qt::Key_Backspace || (ctrl && key == Qt::Key_D);
  if (!handled) return false;
  event->accept();
  if (event->type() == QEvent::ShortcutOverride) return true;

  const bool polygon = splat_gesture_ && splat_gesture_->shape == Shape::polygon;
  if (key == Qt::Key_Escape) {
    splat_gesture_.reset();
    if (QWidget::mouseGrabber() == this) releaseMouse();
    update_overlays();
  } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
    if (polygon && splat_gesture_->points.size() >= 3) finish_splat_point_gesture();
  } else if (key == Qt::Key_Backspace && polygon) {
    // Backspace removes the Polygon's last point, as for pixels.
    splat_gesture_->points.pop_back();
    if (splat_gesture_->points.empty()) splat_gesture_.reset();
    update_overlays();
  } else if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
    if (!delete_selected_splat_points()) status_changed_(QStringLiteral("Select points to delete first"));
  } else {
    editor_.splat_points.clear_selection();
    submit_scene_and_overlays();
    changed_();
  }
  return true;
}

void ProductCanvas::finish_splat_point_gesture() {
  if (!splat_gesture_) return;
  const auto gesture = std::move(*splat_gesture_);
  splat_gesture_.reset();
  if (QWidget::mouseGrabber() == this) releaseMouse();
  const auto owner = splat_point_focus();
  if (!owner) {
    update_overlays();
    return;
  }

  // A click without a drag: Replace deselects; Add, Subtract and Intersect leave the selection.
  const bool click = gesture.shape != Shape::polygon && !gesture.past_click_tolerance;
  if (click && gesture.combine != core::PixelSelectionCombine::replace) {
    update_overlays();
    return;
  }
  const auto outline = click ? std::vector<core::Point>{} : gesture_outline(gesture.shape, gesture.points);
  const auto& document = editor_.session.displayed_document();
  const auto* image = document.raster.find_image(*owner);
  const auto* board = document.owning_artboard(*owner);
  const auto view = board ? spatial_editor_view(board->id) : std::nullopt;
  const auto world = core::spatial_world(document, *owner);
  std::vector<std::uint32_t> found;
  if (outline.size() >= 3 && image && view && world) {
    double left = outline.front().x;
    double right = left;
    double top = outline.front().y;
    double bottom = top;
    for (const auto& point : outline) {
      left = std::min(left, point.x);
      right = std::max(right, point.x);
      top = std::min(top, point.y);
      bottom = std::max(bottom, point.y);
    }
    const auto board_to_world = core::affine_from(board->transform);
    const auto capture = image->splat_source;
    const auto& settings = *image->splat;
    const bool box_only = gesture.shape == Shape::rectangle;

    // Every point is tested where it is drawn: through the object's placement, the view's camera
    // and lens and the artboard. Blocks run on the work pool and keep their order.
    const std::size_t count = capture->count;
    const std::size_t blocks = (count + kBlock - 1) / kBlock;
    std::vector<std::vector<std::uint32_t>> inside(blocks);
    core::parallel_work(blocks, count * 64, [&](std::size_t block) {
      const std::size_t last = std::min(count, (block + 1) * kBlock);
      auto& kept = inside[block];
      for (std::size_t index = block * kBlock; index < last; ++index) {
        const auto centre = core::splat_at(*capture, index).centre;
        if (cropped_away(settings, centre)) continue;
        const auto drawn = core::project_spatial_view_point(*view, world->map({centre[0], centre[1], centre[2]}));
        if (!drawn) continue;
        const auto at = core::transform_point(board_to_world, *drawn);
        if (at.x < left || at.x > right || at.y < top || at.y > bottom) continue;
        if (!box_only && !inside_outline(outline, at)) continue;
        kept.push_back(static_cast<std::uint32_t>(index));
      }
    });
    for (const auto& kept : inside) found.insert(found.end(), kept.begin(), kept.end());
  }

  // The combination, on ascending indices.
  const auto current = editor_.splat_points.selected(*owner);
  std::vector<std::uint32_t> next;
  switch (gesture.combine) {
    case core::PixelSelectionCombine::replace:
      next = std::move(found);
      break;
    case core::PixelSelectionCombine::add:
      std::set_union(current.begin(), current.end(), found.begin(), found.end(), std::back_inserter(next));
      break;
    case core::PixelSelectionCombine::subtract:
      std::set_difference(current.begin(), current.end(), found.begin(), found.end(), std::back_inserter(next));
      break;
    case core::PixelSelectionCombine::intersect:
      std::set_intersection(current.begin(), current.end(), found.begin(), found.end(), std::back_inserter(next));
      break;
  }
  const auto result = editor_.splat_points.select(*owner, std::move(next), core::SelectionGesture::replace);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  submit_scene_and_overlays();
  changed_();
}

bool ProductCanvas::delete_selected_splat_points() {
  const auto owner = splat_point_focus();
  if (!owner || editor_.splat_points.selected(*owner).empty()) return false;
  const auto result = editor_.splat_points.delete_selected(*owner);
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
  } else {
    submit_scene_and_overlays();
    changed_();
  }
  return true;
}

void ProductCanvas::append_splat_point_overlay(renderer::CanvasOverlay& overlay) const {
  const auto owner = splat_point_focus();
  if (!owner) return;
  if (splat_gesture_) {
    auto outline = gesture_outline(splat_gesture_->shape, splat_gesture_->points);
    // The Polygon's rubber band runs to the pointer; Polygon and Lasso show closed.
    if (splat_gesture_->shape == Shape::polygon && pointer_view_) {
      outline.push_back(current_projection().view_to_world({pointer_view_->x(), pointer_view_->y()}));
    }
    if ((splat_gesture_->shape == Shape::polygon || splat_gesture_->shape == Shape::lasso) && !outline.empty()) {
      outline.push_back(outline.front());
    }
    overlay.pixel_selection_gesture.insert(overlay.pixel_selection_gesture.end(), outline.begin(), outline.end());
  }
  const auto selected = editor_.splat_points.selected(*owner);
  if (selected.empty()) return;
  const auto& document = editor_.session.displayed_document();
  // A hidden object draws no points, so none is marked.
  if (!document.effective_visibility(*owner)) return;
  const auto* image = document.raster.find_image(*owner);
  const auto* board = document.owning_artboard(*owner);
  const auto view = board ? spatial_editor_view(board->id) : std::nullopt;
  const auto world = core::spatial_world(document, *owner);
  if (!image || !view || !world) return;

  const auto board_to_world = core::affine_from(board->transform);
  const auto& capture = *image->splat_source;
  const std::size_t stride = (selected.size() + kOverlayPoints - 1) / kOverlayPoints;
  overlay.selected_splat_points.reserve(selected.size() / stride + 1);
  for (std::size_t at = 0; at < selected.size(); at += stride) {
    if (selected[at] >= capture.count) continue;
    const auto centre = core::splat_at(capture, selected[at]).centre;
    const auto drawn = core::project_spatial_view_point(*view, world->map({centre[0], centre[1], centre[2]}));
    if (drawn) overlay.selected_splat_points.push_back(core::transform_point(board_to_world, *drawn));
  }
}

}  // namespace vecto::ui::windows
