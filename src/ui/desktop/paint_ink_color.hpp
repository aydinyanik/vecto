#pragma once
// The shared paint color ("Ink") picker used by the Paint Brush and Fill bars.
// Both tools paint with the same session color (paint_field_brush().color), so
// they show the same control: edits change the color in use in place, and a
// Global swatch picked here stays linked so fills follow it.
#include "vecto/core/editor_services.hpp"

#include <QtCore/QString>

class QWidget;

namespace vecto::ui::windows {
class CompactAppearanceColorControl;
}

namespace vecto_desktop {

[[nodiscard]] vecto::ui::windows::CompactAppearanceColorControl* make_paint_ink_color_control(
    vecto::core::EditorServices& editor, const QString& label, QWidget* parent);

}  // namespace vecto_desktop
