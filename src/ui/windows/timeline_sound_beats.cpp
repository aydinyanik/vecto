#include "timeline_sound_beats.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

const core::SoundObjectIntent* selected_sound_beat_grid(const core::EditorServices& editor) {
  const auto find = [&](const core::Uuid& id) {
    const auto* sound = editor.session.displayed_document().find_sound(id);
    return sound && sound->enabled &&
        sound->sound_signal == core::SoundSignal::rhythm ? sound : nullptr;
  };
  if (editor.session.selection().primary) if (const auto* sound = find(*editor.session.selection().primary)) return sound;
  for (const auto& id : editor.session.selection().ordered) if (const auto* sound = find(id)) return sound;
  return nullptr;
}

void paint_sound_beat_grid(QPainter& painter, const core::EditorServices& editor,
                                 double first_frame, double last_frame, const QRectF& ruler) {
  const auto* sound = selected_sound_beat_grid(editor);
  if (!sound || ruler.width() <= 0 || last_frame <= first_frame) return;
  const double fps = editor.timeline.active_timeline().fps;
  const auto ticks = core::sound_beat_grid(sound->sound, first_frame / fps, last_frame / fps,
      std::max(1, int(ruler.width() / 6)), sound->sound_beats);
  painter.save(); painter.setClipRect(ruler);
  const QColor accent("#caa16d");
  for (const auto& tick : ticks) {
    auto color = accent; color.setAlpha(tick.bar ? 210 : 90);
    painter.setPen(QPen(color, tick.bar ? 1.5 : 1.0));
    const double x = ruler.left() + (tick.seconds * fps - first_frame) / (last_frame - first_frame) * ruler.width();
    painter.drawLine(QPointF(x, ruler.bottom() - (tick.bar ? 12 : 6)), QPointF(x, ruler.bottom()));
  }
  painter.restore();
}

}  // namespace vecto::ui::windows
