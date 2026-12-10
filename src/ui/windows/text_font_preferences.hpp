#pragma once

#include "vecto/core/editor_types.hpp"
#include <QtCore/QSettings>
#include <QtGui/QFontDatabase>

namespace vecto::ui::windows {

void restore_text_creation_font(core::EditorServices& editor);

// Call after acceptance only, never from refresh/hover. Common properties include
// the active rich-text selection and keep mixed components at the previous default.
void remember_text_creation_font(core::EditorServices& editor);
} // namespace vecto::ui::windows
