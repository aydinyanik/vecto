#pragma once
// The Paint Brush's Color Sets (docs/features/color-sets.md) tied to the session
// brush ink: picks become the loose color, in-place edits change the color in use,
// and set operations paint with their result. Per-user tool state, saved between
// sessions (VECTO_COLOR_SETS_PATH overrides the file for tests).

#include "paint_field_brush.hpp"
#include "vecto/application/color_sets.hpp"

#include <QtCore/QString>

#include <functional>

class QObject;

namespace vecto::ui::windows {

[[nodiscard]] const application::ColorSets& paint_color_sets();

// Called after every change while `owner` lives.
void add_paint_color_sets_listener(QObject* owner, std::function<void()> listener);

// Loads the saved sets once and paints with their color in use.
void load_paint_color_sets();

// set_paint_field_brush reports every brush change here: a new ink color selects the
// matching color of the current set or becomes the loose color.
void sync_paint_color_sets(const PaintFieldBrush& brush);

// Sets the brush so the color in use changes in place (Ink picker, hold-C adjust).
void set_paint_field_brush_in_place(PaintFieldBrush brush);

// Runs a Color Sets operation and paints with the resulting color in use.
void update_paint_color_sets(const std::function<bool(application::ColorSets&)>& operation);
// The same for an add/remove operation. Returns the status message for a refusal
// (a full set), otherwise empty.
QString apply_paint_color_set_toggle(const std::function<application::ColorSets::Toggle(application::ColorSets&)>& operation);

// Shift+click on a color (swatch, chip): adds or removes it (docs/features/color-sets.md).
QString toggle_paint_color_set(core::Color color, core::Uuid swatch = {});

// Hold-C finish: Shift adds the adjusted or sampled color and keeps `original`;
// a sample without Shift becomes the loose color and restores `original`.
QString add_paint_color_set_variant(const application::ColorSetColor& original, const PaintFieldBrush& adjusted);
void sample_paint_color_set_to_loose(const application::ColorSetColor& original, const PaintFieldBrush& sampled);

}  // namespace vecto::ui::windows
