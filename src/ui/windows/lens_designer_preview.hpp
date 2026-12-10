#pragma once
#include "vecto/core/document_value_types.hpp"
#include <QtGui/QImage>
#include <QtWidgets/QWidget>
#include <functional>
#include <optional>

namespace vecto::ui::windows {
// The Lens Designer's centre (LF-2b): the live flare image the production renderer
// drew for the frame, with a draggable preview light (a view state, never saved),
// the Lens Center, the light–centre axis and, with Show Triggers, the response
// curve triggers: Center Distance rings around the Lens Center (half and full
// half-diagonal) and the Edge Trigger band (where it starts, the frame edge).
// Coordinates are artboard units; the frame fills the widget at its aspect.
//
// A custom viewport: no shared widget shows a renderer image with a draggable
// handle outside the document canvas (the canvas handles edit the document).
class LensDesignerPreview final : public QWidget {
 public:
  struct View final {
    core::Rect frame{};
    core::Point light{}, center{};
    bool triggers{};
    bool moved{};  // the preview light was dragged away from the document's light
  };
  explicit LensDesignerPreview(QWidget* parent = nullptr);
  void setImage(QImage image, const View& view);
  // Moves the overlays (light handle, axis, triggers) at once; the image follows
  // when its render arrives.
  void setView(const View& view);
  [[nodiscard]] const QImage& image() const { return image_; }
  // The rectangle the frame occupies inside the widget (device independent pixels).
  [[nodiscard]] QRectF frameRect() const;
  [[nodiscard]] QPointF toWidget(core::Point) const;
  [[nodiscard]] core::Point toFrame(QPointF) const;
  // A drag of the preview light (artboard units); `released` ends it. Double-click
  // returns the light to the document's (`reset`).
  std::function<void(core::Point)> moved;
  std::function<void()> released, reset;
  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;

 private:
  QImage image_;
  View view_;
  bool dragging_{};
  std::optional<core::Point> drag_start_;
};
} // namespace vecto::ui::windows
