#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include <QPainter>

namespace vecto::ui::windows {
const core::SoundObjectIntent* selected_sound_beat_grid(const core::EditorServices& editor);
void paint_sound_beat_grid(QPainter& painter, const core::EditorServices& editor,
                                 double first_frame, double last_frame, const QRectF& ruler);
} // namespace vecto::ui::windows
