#pragma once

#include <QtGui/QColor>
#include <QtWidgets/QWidget>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace vecto::ui::windows {

// The channel a hold-C drag adjusts. Tapping C cycles hue → saturation → lightness → hue.
enum class ColorKeyChannel : std::uint8_t { hue, saturation, lightness };
inline constexpr std::size_t color_key_channel_count = 3;

// Hold-C floater: hue, saturation and lightness sliders side by side. The active channel's
// slider is opaque and carries the live color; the other two are faint, so all three values
// stay readable while only one changes. After C is released the sliders stay and can be
// dragged like ordinary sliders until the canvas is clicked or loses focus.
struct ColorKeySlidersState final {
  QColor current;
  // Samples from the start of each channel's range, indexed by ColorKeyChannel.
  std::array<std::vector<QColor>, color_key_channel_count> ramps;
  // Live positions in [0, 1] along each range.
  std::array<double, color_key_channel_count> values{};
  ColorKeyChannel active{ColorKeyChannel::hue};
  // Upright sliders (vertical and diagonal drags) or sliders lying flat (horizontal drags).
  bool upright{true};
  // Shift on the brush ink: a "+" badge shows that releasing adds to the Color Set.
  bool add{};
};

// Pointer drags on the resting sliders.
struct ColorKeySliderCallbacks final {
  // A press on a slider; false when there is nothing to edit.
  std::function<bool(ColorKeyChannel)> press;
  // The pressed slider's value under the pointer, in [0, 1].
  std::function<void(double)> drag;
  std::function<void()> release;
};

class ColorKeySliders final : public QWidget {
public:
  explicit ColorKeySliders(QWidget* parent, ColorKeySliderCallbacks callbacks);
  void set_state(ColorKeySlidersState state);
  // Interactive sliders take pointer input. While C is held they stay input-transparent, so a
  // drag across them keeps reaching the canvas.
  void set_interactive(bool interactive);
  [[nodiscard]] bool interactive() const noexcept { return interactive_; }
  // Pointing at the resting sliders draws all three at full strength. A pen hovering on Wayland
  // sends no Enter or Leave, so any pointer move over the floater turns it on and the canvas turns
  // it off when the pointer is back over the canvas.
  void set_hovered(bool hovered);
  // Docks the floater in the bottom-right corner of the parent widget.
  void dock();
  // Where `value` lies along a channel's slider, in widget coordinates.
  [[nodiscard]] QPointF slider_point(ColorKeyChannel channel, double value) const noexcept {
    return value_point(static_cast<std::size_t>(channel), value);
  }
  // A point on the active slider's interface-chrome ring, away from its marker.
  [[nodiscard]] QPointF surface_point() const noexcept;

protected:
  bool event(QEvent*) override;
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void enterEvent(QEnterEvent*) override;
  void leaveEvent(QEvent*) override;
  void hideEvent(QHideEvent*) override;

private:
  [[nodiscard]] std::optional<std::size_t> slider_at(QPointF point) const noexcept;
  [[nodiscard]] double value_at(std::size_t index, QPointF point) const noexcept;
  // Hover help names the slider under the pointer.
  void hover(std::optional<std::size_t> slider);
  // The slider's capsule and the point at `value` along it.
  [[nodiscard]] QRectF slider_rect(std::size_t index) const noexcept;
  [[nodiscard]] QPointF value_point(std::size_t index, double value) const noexcept;

  ColorKeySlidersState state_;
  ColorKeySliderCallbacks callbacks_;
  bool interactive_{};
  // The pointer is over the resting sliders: all three show at full strength.
  bool hovering_{};
  std::optional<std::size_t> dragging_, hovered_;
};

}  // namespace vecto::ui::windows
