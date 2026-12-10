#pragma once

#include "vecto/application/color_harmony.hpp"

#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

namespace vecto::ui::windows {

// CPANEL-001 picker: a saturation × value field over a hue strip and an alpha strip.
// The perceptual mode is an OKHSV-style square (every point displayable in the
// document gamut); HSB and RYB use device saturation/brightness. Harmony members
// sit on the hue strip. Presentation only: edits leave through the gesture callbacks.
class ColorFieldPicker final : public QWidget {
 public:
  struct Callbacks final {
    std::function<bool()> begin;
    std::function<void(core::Color)> preview;
    std::function<void()> commit;
    std::function<void()> cancel;
    // Harmony marker `index` (> 0) dragged to a hue; the base marker edits color.
    std::function<void(int, double)> harmony_dragged;
  };
  struct HarmonyMarker final {
    core::Color color;
    double hue{};  // Picker hue in degrees.
    bool draggable{true};
  };
  using PrintTest = std::function<std::vector<char>(const std::vector<core::Color>&)>;

  explicit ColorFieldPicker(Callbacks callbacks, QWidget* parent = nullptr);

  void setWheel(application::ColorWheelKind wheel);
  [[nodiscard]] application::ColorWheelKind wheel() const noexcept { return wheel_; }
  void setGamut(core::ColorProfile gamut);
  // Hatches field colors outside the press gamut (null disables).
  void setPrintGamut(PrintTest printable);
  void setColor(core::Color color);
  [[nodiscard]] core::Color color() const noexcept { return color_; }
  void setMixed(bool mixed);
  void setHarmony(std::vector<HarmonyMarker> markers);
  // Extra markers in the field (gradient keys, recolor sources); `active` is emphasized.
  void setFieldMarkers(std::vector<core::Color> colors, int active = -1);
  [[nodiscard]] bool dragging() const noexcept { return drag_ != Drag::none; }

  [[nodiscard]] QSize sizeHint() const override { return {280, kHeight}; }
  [[nodiscard]] QSize minimumSizeHint() const override { return {200, kHeight}; }

  // Automation seams: widget points of a color in the field and of a hue on the strip.
  [[nodiscard]] QPointF fieldPoint(core::Color color) const;
  [[nodiscard]] QPointF huePoint(double hue) const;

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  static constexpr int kFieldHeight = 150, kHueHeight = 16, kAlphaHeight = 12, kGap = 8;
  static constexpr int kHeight = kFieldHeight + kGap + kHueHeight + kGap + kAlphaHeight + 4;
  enum class Drag { none, field, hue, alpha, harmony };
  struct Coordinates final { double hue{}, s{}, v{}, alpha{1}; };
  [[nodiscard]] Coordinates coordinates(core::Color color) const;
  [[nodiscard]] core::Color colorAt(const Coordinates& at) const;
  [[nodiscard]] core::Color hueColor(double hue) const;
  [[nodiscard]] QRectF fieldRect() const;
  [[nodiscard]] QRectF hueRect() const;
  [[nodiscard]] QRectF alphaRect() const;
  void rebuildField();
  void rebuildHue();
  void dragTo(QPointF point);
  void emitPreview(const Coordinates& at);
  void finishDrag(bool commit);
  void nudge(double hue, double s, double v);

  Callbacks callbacks_;
  application::ColorWheelKind wheel_{application::ColorWheelKind::oklch};
  core::ColorProfile gamut_{core::ColorProfile::srgb};
  PrintTest print_test_;
  core::Color color_{76, 141, 255, 255};
  Coordinates at_{};
  bool mixed_{};
  std::vector<HarmonyMarker> harmony_;
  std::vector<core::Color> field_markers_;
  int active_field_marker_{-1};
  QImage field_image_, hue_image_;
  double field_hue_{-1};
  Drag drag_{Drag::none};
  int harmony_drag_{-1};
  Coordinates press_at_{};
};

}  // namespace vecto::ui::windows
