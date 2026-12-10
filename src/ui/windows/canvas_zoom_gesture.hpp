#pragma once
#include "latest_pointer_frame_coalescer.hpp"
#include "vecto/core/evaluator.hpp"
#include <QtCore/QPointF>
#include <QtGui/QCursor>
#include <optional>
class QKeyEvent;
class QMouseEvent;
class QEvent;
namespace vecto::ui::windows {
class ProductCanvas;

// Shared with the Node Graph editor's Z zoom (node_graph_canvas_zoom.cpp).
// The zoom cursor: the theme's zoom-in cursor, else a magnifier.
[[nodiscard]] QCursor canvas_zoom_cursor();
// The zoom factor for pointer travel since the press: right/up zooms in, left/down out.
[[nodiscard]] double canvas_zoom_factor(QPointF travel);

// Scrubby canvas zoom on the Zoom hotkey (Z). Tap for sticky Zoom, or hold and
// drag temporarily, mirroring the sticky Scale/Rotate gesture. Dragging right/up
// zooms in and left/down zooms out around the pressed point. Navigation only:
// the document is never edited. Owned by the canvas; borrows it for its lifetime.
class CanvasZoomGesture final {
 public:
  explicit CanvasZoomGesture(ProductCanvas& canvas);
  bool key(QKeyEvent*);
  bool pointer(QMouseEvent*);
  void event(QEvent*);
  void cancel();
  [[nodiscard]] bool engaged() const noexcept { return mode_ || active_; }

 private:
  void begin(QPointF view);
  void apply(QPointF view);
  void finish(QPointF view);
  void restore_cursor();

  ProductCanvas& canvas_;
  LatestPointerFrameCoalescer updates_;
  std::optional<QCursor> cursor_;
  bool mode_{}, active_{}, held_{}, used_{};
  int key_{};
  QPointF start_;
  core::Point anchor_world_{};
  double start_scale_{1.0};
  core::CanvasCamera start_camera_{};
  bool start_fitted_{};
};
} // namespace vecto::ui::windows
