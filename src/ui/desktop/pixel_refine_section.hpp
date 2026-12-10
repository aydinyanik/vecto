#pragma once
// The Pixel Select bar's inline Refine Edge section: Edge Radius, Smart Radius,
// Smooth, Feather, Contrast, Shift Edge, Decontaminate, Output To, Apply and
// Cancel. It edits the canvas's session settings; the canvas runs the solve.
#include <QtWidgets/QWidget>

#include <functional>

namespace vecto::ui::windows {
class ProductCanvas;
}

namespace vecto_desktop {

class PixelRefineSection final : public QWidget {
 public:
  PixelRefineSection(vecto::ui::windows::ProductCanvas& canvas, QWidget* parent);

  // Shows the canvas's Refine Edge settings and output.
  void refresh() { refresh_(); }

 private:
  vecto::ui::windows::ProductCanvas& canvas_;
  std::function<void()> refresh_;
};

}  // namespace vecto_desktop
