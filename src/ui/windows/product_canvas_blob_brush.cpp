#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/pencil_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtGui/QGuiApplication>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace vecto::ui::windows {

void ProductCanvas::activate_blob_brush_tool() {
  activate_pencil_tool();
  blob_brush_tool_active_ = pencil_tool_active_;
  // Qt sends pen proximity only to the application; hide the ring when the pen lifts away.
  if (!findChild<QObject*>(QStringLiteral("BlobBrushProximity"), Qt::FindDirectChildrenOnly)) {
    struct Proximity final : QObject {
      using QObject::QObject;
      std::function<void()> left;
      bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::TabletLeaveProximity) left();
        return QObject::eventFilter(watched, event);
      }
    };
    auto* proximity = new Proximity(this);
    proximity->setObjectName(QStringLiteral("BlobBrushProximity"));
    proximity->left = [this] {
      if (!blob_brush_tool_active_ || pencil_gesture_active_ || blob_brush_smoothing_ || !pointer_view_) return;
      pointer_view_.reset();
      submit_scene();
    };
    qApp->installEventFilter(proximity);
    // Smoothing keeps relaxing while the brush rests, like the point cloud Relax brush.
    blob_brush_smooth_timer_.setTimerType(Qt::PreciseTimer);
    blob_brush_smooth_timer_.setInterval(16);
    connect(&blob_brush_smooth_timer_, &QTimer::timeout, this, [this] {
      if (blob_brush_smoothing_ && pointer_view_) blob_brush_resize_pointer(*pointer_view_, {}, 1);
    });
  }
  setAccessibleDescription(QStringLiteral(
      "Blob Brush tool active. Drag to paint a filled shape that merges with touching shapes of the "
      "same color. Ctrl-drag erases, Shift-drag smooths the outlines under the brush, Alt-drag changes "
      "the size, Escape cancels."));
  status_changed_(QStringLiteral("Blob Brush · drag to paint · Ctrl erase · Shift smooth · Alt-drag adjusts size · Shift+B"));
  update_overlays(); changed_();
}

bool ProductCanvas::blob_brush_tool_active() const noexcept { return blob_brush_tool_active_; }

const core::BlobBrushSettings& ProductCanvas::blob_brush_settings() const noexcept { return blob_brush_; }

void ProductCanvas::set_blob_brush_settings(const core::BlobBrushSettings& settings) {
  if (!std::isfinite(settings.size)) return;
  blob_brush_ = settings;
  blob_brush_.size = std::clamp(settings.size, 0.1, 10000.0);
  if (blob_brush_tool_active_) submit_scene();
}

core::BlobBrushSettings ProductCanvas::blob_brush_stroke_settings() {
  auto settings = blob_brush_;
  settings.erase = blob_brush_erasing_ = QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier);
  return settings;
}

bool ProductCanvas::blob_brush_resize_pointer(QPointF view, Qt::KeyboardModifiers modifiers, int phase) {
  if (phase == 0) {
    if (!blob_brush_tool_active_) return false;
    if (modifiers.testFlag(Qt::AltModifier)) {
      const double scale = current_projection().scale;
      blob_brush_resize_ = BlobBrushResize{view, blob_brush_.size, scale > 0 ? 1.0 / scale : 1.0};
    } else if (modifiers.testFlag(Qt::ShiftModifier)) {
      if (const auto result = editor_.pencil.begin_blob_smooth(blob_brush_); !result.ok) {
        failed_(QString::fromStdString(result.message));
        return true;
      }
      blob_brush_smoothing_ = true;
      blob_brush_smooth_timer_.start();
      phase = 1;
    } else {
      return false;
    }
    grabMouse();
    if (!blob_brush_smoothing_) return true;
  }
  if (blob_brush_smoothing_) {
    if (phase == 1) {
      pointer_view_ = view;
      const auto center = current_projection().view_to_world({view.x(), view.y()});
      if (const auto result = editor_.pencil.smooth_blob_at(center); !result.ok) failed_(QString::fromStdString(result.message));
    } else {
      blob_brush_smoothing_ = false;
      blob_brush_smooth_timer_.stop();
      const auto result = phase == 2 ? editor_.pencil.commit_blob_smooth() : editor_.pencil.cancel_blob_smooth();
      if (!result.ok) failed_(QString::fromStdString(result.message));
      changed_();
    }
    submit_scene();
    return true;
  }
  if (!blob_brush_resize_) return false;
  auto settings = blob_brush_;
  if (phase == 3) settings.size = blob_brush_resize_->start_size;
  else  // The ring edge follows the pointer horizontally.
    settings.size = blob_brush_resize_->start_size +
        2.0 * (view.x() - blob_brush_resize_->press.x()) * blob_brush_resize_->world_per_pixel;
  if (phase >= 2) blob_brush_resize_.reset();
  else pointer_view_ = blob_brush_resize_->press;
  set_blob_brush_settings(settings);
  if (phase >= 2) changed_();
  return true;
}

// The hover ring shows the brush diameter in document units; Ctrl shows the
// eraser and Shift the smoothing brush.
void ProductCanvas::append_blob_brush_overlay(renderer::CanvasOverlay& overlay) const {
  if (!blob_brush_tool_active_ || pencil_gesture_active_ || !pointer_view_) return;
  const auto projection = current_projection();
  const auto center = projection.view_to_world({pointer_view_->x(), pointer_view_->y()});
  const double radius = blob_brush_.size * 0.5;
  const auto modifiers = QGuiApplication::keyboardModifiers();
  overlay.show_point_cloud_brush = true;
  overlay.point_cloud_brush_center = center;
  overlay.point_cloud_brush_mode = blob_brush_smoothing_ || modifiers.testFlag(Qt::ShiftModifier)
      ? core::PointCloudBrushMode::relax
      : modifiers.testFlag(Qt::ControlModifier) ? core::PointCloudBrushMode::erase : core::PointCloudBrushMode::spray;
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
