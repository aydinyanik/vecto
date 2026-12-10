#include "history_shortcuts.hpp"
#include "hotkey_preferences.hpp"

namespace vecto::ui::windows {

QAbstractSpinBox* history_spin_box(QWidget* field) {
  for (auto* parent = field; parent; parent = parent->parentWidget())
    if (auto* spin = qobject_cast<QAbstractSpinBox*>(parent)) return spin;
  return nullptr;
}

bool local_text_history(QWidget* focus, bool redo, bool apply) {
  // Live numeric properties must undo document intent, not just the QLineEdit's
  // display buffer (which would leave the displayed and authored values apart).
  if (!focus || history_spin_box(focus)) return false;
  if (auto* line = qobject_cast<QLineEdit*>(focus)) {
    if (line->isReadOnly() || !(redo ? line->isRedoAvailable() : line->isUndoAvailable())) return false;
    if (apply) { if (redo) line->redo(); else line->undo(); }
    return true;
  }
  if (auto* text = qobject_cast<QPlainTextEdit*>(focus)) {
    if (text->isReadOnly() || !(redo ? text->document()->isRedoAvailable() : text->document()->isUndoAvailable())) return false;
    if (apply) { if (redo) text->redo(); else text->undo(); }
    return true;
  }
  if (auto* text = qobject_cast<QTextEdit*>(focus)) {
    if (text->isReadOnly() || !(redo ? text->document()->isRedoAvailable() : text->document()->isUndoAvailable())) return false;
    if (apply) { if (redo) text->redo(); else text->undo(); }
    return true;
  }
  return false;
}

HistoryShortcutFilter::HistoryShortcutFilter(QWidget* root, std::function<void(bool, QWidget*)> navigate,
                      std::function<bool(QWidget*)> extra_window)
  : QObject(root), root_(root), navigate_(std::move(navigate)),
      extra_window_(std::move(extra_window)) {
  qApp->installEventFilter(this);
}

bool HistoryShortcutFilter::eventFilter(QObject* watched, QEvent* event) {
  // This application filter sees every event: test the type before walking the focus chain.
  const auto type = event->type();
  if (type != QEvent::FocusOut && type != QEvent::InputMethod && type != QEvent::ShortcutOverride &&
      type != QEvent::KeyPress) return false;
  if (hotkey_editor_owns_keyboard()) return false;
  if (event->type() == QEvent::FocusOut) {
    if (watched->property("historyImePreedit").toBool()) watched->setProperty("historyImePreedit", false);
    return false;
  }
  if (event->type() != QEvent::InputMethod && event->type() != QEvent::ShortcutOverride &&
      event->type() != QEvent::KeyPress) return false;
  auto* widget = qobject_cast<QWidget*>(watched);
  if (!widget) {
    // Native keys arrive at the window before its focused editor. Claim the
    // history chord here too, before Qt can route it to local editing history.
    // Let Qt resolve popup, modal and keyboard-grabber targets normally.
    auto* window = qobject_cast<QWindow*>(watched);
    if (!window || QWidget::keyboardGrabber() || QApplication::activePopupWidget() ||
        QApplication::activeModalWidget()) return false;
    widget = QApplication::focusWidget();
    if (!widget || widget->window()->windowHandle() != window) return false;
  }
  if (!widget || !(widget == root_ || root_->isAncestorOf(widget) ||
      (extra_window_ && extra_window_(widget)))) return false;
  if (event->type() == QEvent::InputMethod) {
    widget->setProperty("historyImePreedit",
        !static_cast<QInputMethodEvent*>(event)->preeditString().isEmpty());
    return false;
  }
  if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return false;
  const auto* key = static_cast<QKeyEvent*>(event);
  const bool redo = hotkeys().matches("RedoMenuAction", *key);
  if (!redo && !hotkeys().matches("UndoMenuAction", *key)) return false;
  auto* focus = QApplication::focusWidget();
  auto* input = focus;
  if (auto* spin = history_spin_box(focus))
    input = spin->findChild<QLineEdit*>(QString{}, Qt::FindDirectChildrenOnly);
  const auto* line = qobject_cast<QLineEdit*>(input);
  const auto* plain = qobject_cast<QPlainTextEdit*>(input);
  const auto* rich = qobject_cast<QTextEdit*>(input);
  const bool typing = (line && !line->isReadOnly()) || (plain && !plain->isReadOnly()) ||
      (rich && !rich->isReadOnly());
  if (typing && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
      ((key->key() >= Qt::Key_Space && key->key() < Qt::Key_Escape) ||
       key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete)) return false;
  event->accept();
  if (event->type() == QEvent::KeyPress) {
    // A spin box is its line editor's focus proxy. Native keys target the
    // spin box, while the preedit event may have reached only the editor.
    if (!widget->property("historyImePreedit").toBool() &&
        !(focus && focus->property("historyImePreedit").toBool()) &&
        !(input && input->property("historyImePreedit").toBool()))
      navigate_(redo, widget);
  }
  return true;
}

}  // namespace vecto::ui::windows
