#pragma once

#include "vecto/core/appearance.hpp"

#include <QtCore/QString>

#include <string_view>

namespace vecto::ui::windows {

// Why a Brush Settings control has no effect on the brush being edited: the
// catalogued help ID shown before the control's own description, or empty when
// the setting applies. A setting counts as unavailable only when neither vector
// strokes nor Paint Layers use it. `field` is the dialog's field key;
// `driven_amount` marks the Amount of a row whose Control is an input.
[[nodiscard]] QString brush_setting_unavailable_help(const core::AppearanceEntry& brush, std::string_view field,
                                                     bool driven_amount);

}  // namespace vecto::ui::windows
