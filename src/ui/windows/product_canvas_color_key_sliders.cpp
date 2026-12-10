#include "product_canvas.hpp"
#include "../tablet_input.hpp"
#include "vecto/application/color_harmony.hpp"
#include "vecto/core/color_animation.hpp"
#include "color_key_preferences.hpp"
#include "color_key_sliders.hpp"
#include "color_picker_support.hpp"

#include <algorithm>

namespace vecto::ui::windows {

// The floater docked in the canvas corner. While C is held it only shows the colors; afterwards it
// stays and its sliders can be dragged like ordinary sliders.
ColorKeySliders& ProductCanvas::color_key_hud() {
  if (!freeform_hud_) {
    freeform_hud_ = new ColorKeySliders(this, {
        [this](ColorKeyChannel channel) { return press_color_key_slider(channel); },
        [this](double value) { drag_color_key_slider(value); },
        [this] { release_color_key_slider(); }});
  }
  return *freeform_hud_;
}

void ProductCanvas::persist_color_key_sliders(core::Color current, double hue) {
  auto& hud = color_key_hud();
  hud.set_state(color_key_sliders_state(current, hue, color_key_direction()));
  hud.set_interactive(true);
  hud.dock();
  hud.show();
}

// Clicking, scrolling or keying the canvas, or the canvas losing focus, puts the sliders away.
void ProductCanvas::dismiss_color_key_sliders() {
  if (freeform_gesture_ || !freeform_hud_ || !freeform_hud_->isVisible()) return;
  freeform_hud_->hide();
}

// A press on a resting slider edits the same colors a C hold would, one undo step per drag.
bool ProductCanvas::press_color_key_slider(ColorKeyChannel channel) {
  if (freeform_gesture_) return false;
  std::string label;
  auto gesture = color_key_gesture(std::nullopt, label, true);
  if (!gesture) {
    // Nothing to edit any more, for example after the selection changed elsewhere.
    dismiss_color_key_sliders();
    return false;
  }
  color_key_channel_ = channel;
  gesture->slider = true;
  begin_color_gesture(std::move(*gesture), label, Qt::NoModifier,
                      mapFromGlobal(vecto::ui::TabletInput::cursor_position()));
  return freeform_gesture_.has_value();
}

// `value` is the pressed slider's position; the reference color lands on it and every other color
// moves by the same amount, as with a C drag.
void ProductCanvas::drag_color_key_slider(double value) {
  if (!freeform_gesture_ || !freeform_gesture_->slider) return;
  auto& gesture = *freeform_gesture_;
  const auto& reference = gesture.color_slots.front();
  const auto gamut = document_color_profile(*this);
  double delta = 0.0;
  switch (color_key_channel_) {
    case ColorKeyChannel::hue:
      // The top of the hue range stays at the top instead of wrapping to 0°.
      delta = std::min(value * 360.0, 359.99) - reference.hue;
      break;
    case ColorKeyChannel::saturation:
      delta = value - application::okhsv_coordinates(reference.color, gamut)[0];
      break;
    case ColorKeyChannel::lightness:
      delta = value - core::animation_oklch(reference.color).lightness;
      break;
  }
  gesture.moved = true;
  if (!apply_color_key_values(color_key_shift(delta))) {
    finish_freeform_gesture({}, true);
    return;
  }
  show_freeform_hud();
}

void ProductCanvas::release_color_key_slider() {
  if (!freeform_gesture_ || !freeform_gesture_->slider) return;
  finish_freeform_gesture(mapFromGlobal(vecto::ui::TabletInput::cursor_position()));
}

// Each slider previews what its channel produces from the live color, matching the drag math.
ColorKeySlidersState ProductCanvas::color_key_sliders_state(core::Color current, double hue,
                                                           ColorKeyDirection direction) const {
  const auto gamut = document_color_profile(*this);
  const auto opaque = [](core::Color color) { color.alpha = 1.0; return qt_color(color); };
  ColorKeySlidersState state;
  state.current = opaque(current);
  state.active = color_key_channel_;
  state.upright = direction != ColorKeyDirection::horizontal;
  constexpr int hue_samples = 37, value_samples = 21;
  const auto sv = application::okhsv_coordinates(current, gamut);
  const auto lch = core::animation_oklch(current);
  auto& hues = state.ramps[static_cast<std::size_t>(ColorKeyChannel::hue)];
  auto& saturations = state.ramps[static_cast<std::size_t>(ColorKeyChannel::saturation)];
  auto& lightnesses = state.ramps[static_cast<std::size_t>(ColorKeyChannel::lightness)];
  for (int i = 0; i < hue_samples; ++i)
    hues.push_back(opaque(application::okhsv_color(360.0 * i / (hue_samples - 1), sv[0], sv[1], 1.0, gamut)));
  for (int i = 0; i < value_samples; ++i) {
    const double t = double(i) / (value_samples - 1);
    saturations.push_back(opaque(application::okhsv_color(hue, t, sv[1], 1.0, gamut)));
    auto sample = lch; sample.hue = hue; sample.lightness = t;
    lightnesses.push_back(opaque(application::gamut_map_oklch(core::animation_rgb(sample), gamut)));
  }
  state.values = {hue / 360.0, sv[0], lch.lightness};
  return state;
}

}  // namespace vecto::ui::windows
