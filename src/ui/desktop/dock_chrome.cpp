#include "dock_chrome.hpp"

#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/application/workspace.hpp"

#include <QtWidgets/QFrame>
#include <QtWidgets/QPushButton>

#include <algorithm>

namespace vecto_desktop {

DockChrome::DockChrome(DesktopShell& shell, QWidget& window, QWidget& context,
                       std::function<void()> reset_panels)
    : QObject(&window), shell_(shell), window_(window) {
  reset_workspace_ = new QPushButton(QStringLiteral("Reset Workspace"), &context);
  dock_narrower_ = new QPushButton(QStringLiteral("Dock −"), &context);
  dock_wider_ = new QPushButton(QStringLiteral("Dock +"), &context);
  dock_narrower_->hide();
  dock_wider_->hide();
  reset_workspace_->hide();
  connect(reset_workspace_, &QPushButton::clicked, this, [this, reset_panels = std::move(reset_panels)] {
    auto& workspace = shell_.workspace();
    workspace = vecto::application::default_workspace();
    reset_panels();
    shell_.canvas().set_snap_preferences(workspace.snap_preferences);
    shell_.apply_layout();
    shell_.persist_layout();
  });
  connect(dock_narrower_, &QPushButton::clicked, this, [this] {
    auto& workspace = shell_.workspace();
    workspace.right_dock_width = std::max(460, workspace.right_dock_width - 24);
    shell_.apply_layout();
    shell_.persist_layout();
  });
  connect(dock_wider_, &QPushButton::clicked, this, [this] {
    auto& workspace = shell_.workspace();
    workspace.right_dock_width = std::min(760, workspace.right_dock_width + 24);
    shell_.apply_layout();
    shell_.persist_layout();
  });
}

void DockChrome::create_right_dock() {
  right_dock_ = new QFrame(&window_);
  right_dock_->setObjectName(QStringLiteral("rightDock"));
  collapse_dock_ = new QPushButton(right_dock_);
  collapse_dock_->setObjectName(QStringLiteral("rightDockToggle"));
  connect(collapse_dock_, &QPushButton::clicked, this, [this] {
    auto& workspace = shell_.workspace();
    workspace.right_dock_collapsed = !workspace.right_dock_collapsed;
    shell_.apply_layout();
    shell_.persist_layout();
  });
}

void DockChrome::place_workspace_buttons(int window_width) {
  dock_narrower_->setGeometry(std::max(612, window_width - 558), 3, 68, 30);
  dock_wider_->setGeometry(std::max(684, window_width - 486), 3, 68, 30);
  reset_workspace_->setGeometry(std::max(998, window_width - 172), 3, 166, 30);
}

void DockChrome::place_right_dock(int window_width, int top, int height, bool collapsed, bool visible) {
  right_dock_->setGeometry(window_width - 44, top, 40, collapsed ? height : 34);
  // A crowded native tab strip needs its scroll buttons unobscured. The View
  // menu's right-dock toggle remains available when no header space is free.
  right_dock_->setVisible(visible);
  collapse_dock_->setProperty("mutedDockButton", true);
  vecto::ui::windows::set_icon_button(collapse_dock_, collapsed ? u"panel-right-open" : u"panel-right-close",
                                      collapsed ? QStringLiteral("Expand right panel")
                                                : QStringLiteral("Minimize right panel"));
  collapse_dock_->setGeometry(right_dock_->width() - 38, 2, 36, 30);
  right_dock_->raise();
  collapse_dock_->raise();
}

}  // namespace vecto_desktop
