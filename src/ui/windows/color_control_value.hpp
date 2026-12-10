#pragma once
#include "vecto/core/color.hpp"
#include <QtCore/QPointer>

namespace vecto::ui::windows {
// Normal full-color value submission shared by swatches, cards and resets.
// Copy callbacks and guard the widget across synchronous inspector rebuilds.
template <typename Control, typename Callbacks>
void edit_color_value(Control& control, Callbacks callbacks, core::Color value) {
  const QPointer<Control> alive(&control);
  if (!callbacks.begin_sampling || !callbacks.begin_sampling() || !alive) return;
  control.setColor(value);
  control.setMixedColor(false);
  if (callbacks.preview) callbacks.preview(value);
  if (alive && callbacks.commit) callbacks.commit();
}
} // namespace vecto::ui::windows
