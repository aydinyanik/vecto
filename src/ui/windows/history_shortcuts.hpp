#pragma once
#include <QtCore/QPointer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QTextEdit>
#include <QtGui/QInputMethodEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QWindow>
#include <functional>

namespace vecto::ui::windows {
QAbstractSpinBox* history_spin_box(QWidget* field);
bool local_text_history(QWidget* focus, bool redo, bool apply = true);
// Application-level filter precedes widget-local ShortcutOverride handling.
// It owns only history chords and only this document window's input surfaces.
class HistoryShortcutFilter final : public QObject {
 public:
  HistoryShortcutFilter(QWidget* root, std::function<void(bool, QWidget*)> navigate,
                        std::function<bool(QWidget*)> extra_window = {});
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  QWidget* root_;
  std::function<void(bool, QWidget*)> navigate_;
  std::function<bool(QWidget*)> extra_window_;
};
} // namespace vecto::ui::windows
