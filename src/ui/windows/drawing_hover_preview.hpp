#pragma once
#include "drawing_thumbnails.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QPoint>

class QLabel;

namespace vecto::ui::windows {

// Preview of one drawing in a tooltip window beside the pointer, kept on screen.
class DrawingHoverPreview final {
 public:
  enum class Side : std::uint8_t { right, left };
  // `height` is a DrawingThumbnails bucket.
  explicit DrawingHoverPreview(DrawingThumbnails& thumbnails, int height = DrawingThumbnails::kLarge, Side side = Side::right);
  ~DrawingHoverPreview();
  DrawingHoverPreview(const DrawingHoverPreview&) = delete;
  DrawingHoverPreview& operator=(const DrawingHoverPreview&) = delete;

  void show(const core::Uuid& drawing, QPoint global);
  void hide();
  // Shows a thumbnail that finished loading for the drawing on display.
  void refresh();

 private:
  [[nodiscard]] QPoint position() const;

  DrawingThumbnails& thumbnails_;
  int height_;
  Side side_;
  QLabel* label_{};
  core::Uuid drawing_;
  QPoint global_;
};
}  // namespace vecto::ui::windows
