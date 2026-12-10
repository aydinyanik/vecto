#pragma once

#include "gradient_ramp_control.hpp"
#include "swatch_link_ui.hpp"

#include <QtWidgets/QBoxLayout>

#include <functional>
#include <vector>

namespace vecto::ui::windows {

// SWATCH-002 gradient editor link presentation, shared by the Fill and Stroke
// gradient editors and the gradient swatch editor.
using GradientStopColorAddresses =
    std::function<std::vector<core::AnimationPropertyAddress>(const core::Uuid& stop)>;

// Adds a gradient-level chain badge (Make Unique) to `badge_row` for the gradient
// field addresses from `fields`, a Make Unique field menu on the ramp, chain marks
// on stops whose color links to a color swatch, and swatch drops onto the ramp:
// gradient swatches apply to the fields, color swatches link (or copy) the stop
// under the pointer or add a stop on an empty part of the ramp. Stops of a linked
// field resolve to the swatch's own stops.
SwatchLinkBadge* bind_gradient_swatch_link(core::EditorServices& editor, GradientRampControl& ramp, QBoxLayout& badge_row,
                                           SwatchLinkBadge::AddressProvider fields,
                                           GradientStopColorAddresses stop_colors,
                                           std::function<void()> changed, std::function<void(QString)> failed);

// Swatch drops and stop chain marks alone, for a ramp editing the same gradient fields
// without its own chain badge (bind_gradient_swatch_link adds the badge).
void bind_gradient_swatch_drops(core::EditorServices& editor, GradientRampControl& ramp,
                                SwatchLinkBadge::AddressProvider fields, GradientStopColorAddresses stop_colors,
                                std::function<void()> changed, std::function<void(QString)> failed);

// Swatch drops for a ramp whose stops are plain values with no gradient field to link:
// a gradient swatch copies its stops and a color swatch or chip recolors the stop under
// the pointer or adds a stop on an empty part of the ramp, through the ramp's own edit
// callbacks and undo record.
void bind_gradient_swatch_copy(core::EditorServices& editor, GradientRampControl& ramp);

// The entry a gradient editor shows: a field linked to a gradient swatch shows
// the swatch's resolved stops at the current frame (owner local stops unchanged).
[[nodiscard]] core::AppearanceEntry displayed_gradient_entry(const core::EditorServices& editor, const core::Uuid& owner,
                                                             core::AppearanceEntry entry);

}  // namespace vecto::ui::windows
