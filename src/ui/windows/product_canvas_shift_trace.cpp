#include "product_canvas.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
core::AffineTransform about(core::Point pivot, core::AffineTransform linear) {
  return core::compose(core::AffineTransform{1, 0, 0, 1, pivot.x, pivot.y},
                       core::compose(linear, core::AffineTransform{1, 0, 0, 1, -pivot.x, -pivot.y}));
}
}  // namespace

bool ProductCanvas::shift_trace_press(QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!editor_.drawing_layers.drawing_session().shift_trace || !editor_.drawing_layers.drawing_session().onion) return false;
  auto targets = editor_.drawing_layers.trace_ghost_targets();
  const auto pivot = editor_.drawing_layers.trace_ghost_pivot(targets);
  if (!pivot) return false;
  using Mode = ShiftTraceDrag::Mode;
  shift_trace_drag_ = ShiftTraceDrag{
      modifiers.testFlag(Qt::ShiftModifier) ? Mode::rotate : modifiers.testFlag(Qt::AltModifier) ? Mode::scale : Mode::move,
      current_projection().view_to_world({view.x(), view.y()}), *pivot, std::move(targets), editor_.drawing_layers.onion_trace()};
  return true;
}

bool ProductCanvas::shift_trace_move(QPointF view) {
  if (!shift_trace_drag_) return false;
  const auto& drag = *shift_trace_drag_;
  const auto point = current_projection().view_to_world({view.x(), view.y()});
  core::AffineTransform delta;
  using Mode = ShiftTraceDrag::Mode;
  if (drag.mode == Mode::move) {
    delta = {1, 0, 0, 1, point.x - drag.press.x, point.y - drag.press.y};
  } else if (drag.mode == Mode::rotate) {
    const double angle = std::atan2(point.y - drag.pivot.y, point.x - drag.pivot.x) -
                         std::atan2(drag.press.y - drag.pivot.y, drag.press.x - drag.pivot.x);
    delta = about(drag.pivot, {std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle), 0, 0});
  } else {
    const double from = std::hypot(drag.press.x - drag.pivot.x, drag.press.y - drag.pivot.y);
    const double scale = from > 1e-6 ? std::clamp(std::hypot(point.x - drag.pivot.x, point.y - drag.pivot.y) / from, 0.05, 20.0) : 1.0;
    delta = about(drag.pivot, {scale, 0, 0, scale, 0, 0});
  }
  auto offsets = drag.start;
  for (const auto& drawing : drag.targets) {
    auto found = std::ranges::find(offsets, drawing, &std::pair<core::Uuid, core::AffineTransform>::first);
    if (found == offsets.end()) found = offsets.insert(offsets.end(), {drawing, core::AffineTransform{}});
    found->second = core::compose(delta, found->second);
  }
  editor_.drawing_layers.set_onion_trace(std::move(offsets));
  submit_scene();
  return true;
}

bool ProductCanvas::shift_trace_release(bool cancel) {
  if (!shift_trace_drag_) return false;
  if (cancel) {
    editor_.drawing_layers.set_onion_trace(shift_trace_drag_->start);
    submit_scene();
  }
  shift_trace_drag_.reset();
  return true;
}

}  // namespace vecto::ui::windows
