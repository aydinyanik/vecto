#pragma once
#include "../../application/selection_resize.hpp"
#include "transform_handle_widget.hpp"
#include <QtCore/QPointF>
#include <QtGui/QCursor>
#include <optional>
class QKeyEvent;
class QMouseEvent;
class QEvent;
namespace vecto::ui::windows {
class ProductCanvas;
// Owned by the canvas; borrows it for the lifetime of the widget.
class SelectionTransformGesture final {
 public:
  explicit SelectionTransformGesture(ProductCanvas& canvas) : canvas_(canvas) {}
  bool begin(TransformHandle, QPointF, bool shortcut = false);
  bool sample(QPointF);
  bool key(QKeyEvent*);
  bool pointer(QMouseEvent*);
  void event(QEvent*);
  void clear_drag();
  void cancel();
  // After a 3D Rotate or Scale drag of the tapped mode, show the mode's cursor again.
  void resume_cursor();
  [[nodiscard]] bool multiple() const;
  [[nodiscard]] std::optional<std::array<core::Point, 4>> quad() const;
 private:
  ProductCanvas& canvas_;
  core::SelectionResize plan_;
  std::optional<TransformHandle> mode_;
  std::optional<QCursor> cursor_;
  bool active_{}, shortcut_{}, held_{}, used_{}, shape_{}, rotating_{}, curve_{};
  bool spatial_{}; // The key went down over a 3D selection: hold drags, a tap chooses the gizmo.
  core::Point curve_pivot_{};
  int key_{};
  QPointF start_;
  core::Point anchor_{}, factors_{1, 1};
  double degrees_{};
  // Handle rotation accumulates per sample so full turns survive (360, -450).
  double rotation_radians_{};
  std::optional<double> rotation_pointer_angle_;
};
} // namespace vecto::ui::windows
