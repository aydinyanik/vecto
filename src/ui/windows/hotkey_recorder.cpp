#include "hotkey_recorder.hpp"

namespace vecto::ui::windows {
namespace {
bool modifier_key(int key) {
  return key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta;
}
}

HotkeyRecorder::HotkeyRecorder(QWidget* parent) : QPushButton(parent) {
  setObjectName(QStringLiteral("HotkeyRecorder"));
  setAccessibleName(QStringLiteral("Record shortcut"));
  setAutoDefault(false);
  setMinimumWidth(80);
  connect(this, &QPushButton::clicked, this, &HotkeyRecorder::start_recording);
}

void HotkeyRecorder::set_binding(HotkeyBinding binding, bool gesture) {
  binding_ = binding; gesture_ = gesture; stop_recording();
}

void HotkeyRecorder::set_prompt(QString text, QString tooltip) {
  prompt_ = std::move(text); prompt_tooltip_ = std::move(tooltip); stop_recording();
}

void HotkeyRecorder::start_recording() {
  recording_ = true; pending_modifiers_ = {};
  setText(QStringLiteral("Press keys…"));
  setToolTip(gesture_ ? QStringLiteral("Press a held key or modifier. Escape cancels.") :
                       QStringLiteral("Press a shortcut, including any modifiers. Escape cancels."));
  setFocus(Qt::OtherFocusReason);
}

void HotkeyRecorder::stop_recording() {
  recording_ = false; pending_modifiers_ = {};
  auto chord = binding_.sequence().toString(QKeySequence::NativeText);
  if (!binding_.key && binding_.modifiers) chord = binding_.text().section(QStringLiteral(" + "), 0, 0);
  setText(!prompt_.isEmpty() ? prompt_ : !chord.isEmpty() ? chord :
      gesture_ ? QStringLiteral("Record held key…") : QStringLiteral("Record shortcut…"));
  setToolTip(prompt_.isEmpty() ? QStringLiteral("Click, then press your new shortcut. Escape cancels recording.") : prompt_tooltip_);
}

bool HotkeyRecorder::event(QEvent* event) {
  if (recording_ && event->type() == QEvent::ShortcutOverride) { event->accept(); return true; }
  // Record Tab as well, so validation can explain why it is reserved.
  if (recording_ && event->type() == QEvent::KeyPress) {
    keyPressEvent(static_cast<QKeyEvent*>(event)); return true;
  }
  return QPushButton::event(event);
}

void HotkeyRecorder::keyPressEvent(QKeyEvent* event) {
  if (!recording_) { QPushButton::keyPressEvent(event); return; }
  event->accept();
  if (event->isAutoRepeat()) return;
  if (event->key() == Qt::Key_Escape) { stop_recording(); return; }
  if (modifier_key(event->key())) { pending_modifiers_ = event->modifiers(); return; }
  const auto mods = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
  stop_recording();
  if (recorded) recorded(event->key(), mods);
}

void HotkeyRecorder::keyReleaseEvent(QKeyEvent* event) {
  if (recording_ && gesture_ && modifier_key(event->key()) && pending_modifiers_ && !event->isAutoRepeat()) {
    const auto mods = pending_modifiers_;
    stop_recording();
    if (recorded) recorded(0, mods);
    event->accept(); return;
  }
  if (recording_) { event->accept(); return; }
  QPushButton::keyReleaseEvent(event);
}

void HotkeyRecorder::focusOutEvent(QFocusEvent* event) {
  stop_recording(); QPushButton::focusOutEvent(event);
}

}  // namespace vecto::ui::windows
