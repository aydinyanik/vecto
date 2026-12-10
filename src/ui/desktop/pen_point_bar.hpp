#pragma once
// The Pen tool's floating canvas bar for selected points: point type and handle
// operations, topology edits, Bind Points to Nulls and Set Key on Point. Each
// operation applies to every selected anchor as one undoable edit.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

#include <vector>

class QToolButton;

namespace vecto_desktop {

class PenPointBar final : public QFrame {
 public:
  PenPointBar(DesktopShell& shell, QWidget* parent);

  // Shown while the Pen tool is active, no path is being drawn and anchors of the
  // primary path are selected.
  void sync(bool pen_active);

 private:
  DesktopShell& shell_;
  std::vector<QToolButton*> node_actions_;
  QToolButton* bind_nulls_{};
  QToolButton* set_key_{};
};

}  // namespace vecto_desktop
