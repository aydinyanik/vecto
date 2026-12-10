#pragma once
// Window chrome for the docks: the right dock's collapse toggle, and the hidden
// Reset Workspace and dock width buttons that keep their commands reachable.
#include "desktop_shell.hpp"

#include <QtCore/QObject>

#include <functional>

class QFrame;
class QPushButton;

namespace vecto_desktop {

class DockChrome final : public QObject {
 public:
  // `reset_panels` restores the default dock arrangement on Reset Workspace.
  DockChrome(DesktopShell& shell, QWidget& window, QWidget& context, std::function<void()> reset_panels);

  // Created after the context toolbar, before the docked pages it parents first.
  void create_right_dock();
  void place_workspace_buttons(int window_width);
  // `height` is the right dock's height when collapsed; `visible` when the
  // collapsed strip shows or the dock header has room for the toggle.
  void place_right_dock(int window_width, int top, int height, bool collapsed, bool visible);

  [[nodiscard]] QFrame* right_dock() const noexcept { return right_dock_; }
  [[nodiscard]] QPushButton* collapse_button() const noexcept { return collapse_dock_; }
  [[nodiscard]] QPushButton* reset_workspace_button() const noexcept { return reset_workspace_; }
  [[nodiscard]] QPushButton* narrower_button() const noexcept { return dock_narrower_; }
  [[nodiscard]] QPushButton* wider_button() const noexcept { return dock_wider_; }

 private:
  DesktopShell& shell_;
  QWidget& window_;
  QFrame* right_dock_{};
  QPushButton *collapse_dock_{}, *reset_workspace_{}, *dock_narrower_{}, *dock_wider_{};
};

}  // namespace vecto_desktop
