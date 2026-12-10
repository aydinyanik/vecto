#pragma once
#include <QtCore/QObject>
#include <QtCore/QPointer>
class QDockWidget;
class QPushButton;
class QBoxLayout;
class QWidget;
namespace vecto::ui::windows {
class WindowHeader;
// Borrows the editor's first toolbar row while detached; restores it on return.
// The dock owns the chrome, and the existing editor owns its toolbar and content.
class EditorDockChrome final : public QObject {
 public:
  EditorDockChrome(QDockWidget& dock, QWidget& editor, bool borrow_toolbar);
  void attach();
  void restore();
  QPushButton* grip() const;
 private:
  void floatingChanged();
  QDockWidget& dock_;
  QPointer<QWidget> editor_;
  QPointer<WindowHeader> header_;
  QPointer<QWidget> toolbar_;
  QPointer<QWidget> toolbar_host_;
  QPointer<QPushButton> grip_;
  QBoxLayout* editor_layout_{};
  QBoxLayout* header_layout_{};
  bool attached_{};
};
} // namespace vecto::ui::windows
