#pragma once

#include <QtCore/QTimer>
#include <QtGui/QColor>
#include <QtWidgets/QWidget>

#include <optional>
#include <vector>

namespace vecto::ui::windows {

// After X cycles the Paint Brush's Color Set: the set beside the pointer for a moment,
// with the new color marked, so the eyes can stay on the canvas. Input-transparent.
class ColorSetFlash final : public QWidget {
 public:
  explicit ColorSetFlash(QWidget* parent);
  // `active` is empty when the loose color is in use; `loose` is then shown alone.
  void flash(std::vector<QColor> colors, std::optional<std::size_t> active, QColor loose, QPoint global);

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  std::vector<QColor> colors_;
  std::optional<std::size_t> active_;
  QColor loose_;
  QTimer hide_timer_;
};

}  // namespace vecto::ui::windows
