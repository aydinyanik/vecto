#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/pencil_commands.hpp"

#include <QtGui/QGuiApplication>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {

void ProductCanvas::activate_twirl_tool() {
  activate_pencil_tool();
  twirl_tool_active_ = pencil_tool_active_;
  if (twirl_timer_.objectName().isEmpty()) {
    twirl_timer_.setObjectName(QStringLiteral("TwirlTimer"));
    twirl_timer_.setTimerType(Qt::PreciseTimer);
    twirl_timer_.setInterval(16);
    connect(&twirl_timer_, &QTimer::timeout, this, [this] {
      if (!twirl_gesture_) return;
      twirl_step();
      submit_scene();
    });
  }
  setAccessibleDescription(QStringLiteral(
      "Twirl tool active. Hold the mouse button over curves to twirl them around the brush center; "
      "they keep turning while the button is held. Ctrl twirls the other way, Alt-drag changes the size, "
      "Escape cancels. With a selection, only the selected curves twirl."));
  status_changed_(QStringLiteral("Twirl · hold over curves · Ctrl reverses · Alt-drag adjusts size"));
  update_overlays(); changed_();
}

bool ProductCanvas::twirl_tool_active() const noexcept { return twirl_tool_active_; }

const core::TwirlSettings& ProductCanvas::twirl_settings() const noexcept { return twirl_; }

void ProductCanvas::set_twirl_settings(const core::TwirlSettings& settings) {
  if (!std::isfinite(settings.size) || !std::isfinite(settings.rate) || !std::isfinite(settings.detail) ||
      !std::isfinite(settings.simplify)) return;
  twirl_.size = std::clamp(settings.size, 0.1, 10000.0);
  twirl_.rate = std::clamp(settings.rate, -3600.0, 3600.0);
  twirl_.detail = std::clamp(settings.detail, 1.0, 10.0);
  twirl_.simplify = std::clamp(settings.simplify, 0.0, 100.0);
  if (twirl_tool_active_) submit_scene();
}

// Each step turns by the time since the previous one, so pointer motion and the
// resting timer twirl at the same rate.
void ProductCanvas::twirl_step() {
  if (!twirl_gesture_ || !pointer_view_) return;
  const double seconds = static_cast<double>(twirl_clock_.nsecsElapsed()) * 1e-9;
  twirl_clock_.start();
  const auto center = current_projection().view_to_world({pointer_view_->x(), pointer_view_->y()});
  const bool reverse = QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier);
  if (const auto result = editor_.pencil.twirl_at(center, seconds, reverse); !result.ok)
    failed_(QString::fromStdString(result.message));
}

bool ProductCanvas::twirl_pointer(QPointF view, Qt::KeyboardModifiers modifiers, int phase) {
  if (phase == 0) {
    if (!twirl_tool_active_) return false;
    if (modifiers.testFlag(Qt::AltModifier)) {
      const double scale = current_projection().scale;
      twirl_resize_ = BlobBrushResize{view, twirl_.size, scale > 0 ? 1.0 / scale : 1.0};
    } else {
      if (const auto result = editor_.pencil.begin_twirl(twirl_); !result.ok) {
        failed_(QString::fromStdString(result.message));
        return true;
      }
      twirl_gesture_ = true;
      pointer_view_ = view;
      twirl_clock_.start();
      twirl_timer_.start();
    }
    grabMouse();
    return true;
  }
  if (twirl_gesture_) {
    if (phase == 1) {
      pointer_view_ = view;
      twirl_step();
    } else {
      twirl_gesture_ = false;
      twirl_timer_.stop();
      const auto result = phase == 2 ? editor_.pencil.commit_twirl() : editor_.pencil.cancel_twirl();
      if (!result.ok) failed_(QString::fromStdString(result.message));
      changed_();
    }
    submit_scene();
    return true;
  }
  if (!twirl_resize_) return false;
  auto settings = twirl_;
  if (phase == 3) settings.size = twirl_resize_->start_size;
  else  // The ring edge follows the pointer horizontally.
    settings.size = twirl_resize_->start_size + 2.0 * (view.x() - twirl_resize_->press.x()) * twirl_resize_->world_per_pixel;
  if (phase >= 2) twirl_resize_.reset();
  else pointer_view_ = twirl_resize_->press;
  set_twirl_settings(settings);
  if (phase >= 2) changed_();
  return true;
}

// The hover ring shows the brush diameter in document units.
void ProductCanvas::append_twirl_overlay(renderer::CanvasOverlay& overlay) const {
  if (!twirl_tool_active_ || !pointer_view_) return;
  const auto projection = current_projection();
  const auto center = projection.view_to_world({pointer_view_->x(), pointer_view_->y()});
  const double radius = twirl_.size * 0.5;
  overlay.show_point_cloud_brush = true;
  overlay.point_cloud_brush_center = center;
  overlay.point_cloud_brush_mode = core::PointCloudBrushMode::orient;
  overlay.point_cloud_brush_fill.reset();
  const auto segments = static_cast<std::size_t>(
      std::clamp(std::ceil(radius * projection.scale * std::numbers::pi / 3.0), 48.0, 256.0));
  overlay.point_cloud_brush_outline.clear();
  overlay.point_cloud_brush_outline.reserve(segments + 1);
  for (std::size_t index = 0; index <= segments; ++index) {
    const double angle = static_cast<double>(index) / static_cast<double>(segments) * std::numbers::pi * 2.0;
    overlay.point_cloud_brush_outline.push_back(
        {center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius});
  }
}

}  // namespace vecto::ui::windows
