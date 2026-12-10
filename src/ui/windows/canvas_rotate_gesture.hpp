#pragma once

#include "latest_pointer_frame_coalescer.hpp"
#include "vecto/core/canvas_view_rotation.hpp"

#include <QtCore/QPointF>
#include <QtGui/QCursor>

#include <optional>

class QEvent;
class QKeyEvent;
class QMouseEvent;
class QTabletEvent;

namespace vecto::ui::windows {
class ProductCanvas;

// Rotate View drag on the Rotate View Canvas gesture (default Shift + middle
// drag, so a pen side button works). The view turns about the viewport center
// by the angle the pointer sweeps around it; Ctrl snaps to 15 degree steps and
// Escape restores the angle from before the drag. Navigation only: the
// document is never edited. Owned by the canvas; borrows it for its lifetime.
class CanvasRotateGesture final {
 public:
  explicit CanvasRotateGesture(ProductCanvas& canvas);

  // A press that matches the gesture binding starts a rotation.
  bool press(QMouseEvent* event);
  // Moves and the release of an active rotation.
  bool pointer(QMouseEvent* event);
  // A stylus side button arrives as tablet events: press, moves and release.
  bool tablet(QTabletEvent* event);
  // Escape cancels; Ctrl changes snapping without moving the pointer.
  bool key(QKeyEvent* event);
  void event(QEvent* event);
  void cancel();
  [[nodiscard]] bool active() const noexcept { return active_; }

 private:
  bool begin(QPointF view, Qt::MouseButton button, Qt::KeyboardModifiers modifiers);
  void apply(QPointF view);
  void finish(QPointF view);
  [[nodiscard]] double angle_at(QPointF view) const;

  ProductCanvas& canvas_;
  LatestPointerFrameCoalescer updates_;
  std::optional<QCursor> cursor_;
  bool active_{};
  bool snap_{};
  Qt::MouseButton button_{Qt::NoButton};
  QPointF start_;
  QPointF latest_;
  double start_angle_{};
  core::CanvasViewRotation start_rotation_{};
};

}  // namespace vecto::ui::windows
