#pragma once
// The command palette: the header search popup listing every menu action, rail
// tool, artboard and scene object, and running or selecting the chosen entry.
#include "desktop_shell.hpp"

#include <QtCore/QObject>

#include <vector>

class QWidget;
namespace vecto::core { struct Uuid; }
namespace vecto::ui::windows {
class CommandSearchPopup;
struct CommandPaletteEntry;
}

namespace vecto_desktop {

class HeaderBar;
class ToolRail;

class CommandPalette final : public QObject {
 public:
  CommandPalette(DesktopShell& shell, QWidget& window);

  // Builds the popup once the menu bar and the tool rail are filled.
  void create(HeaderBar& header, ToolRail& tool_rail);
  [[nodiscard]] std::vector<vecto::ui::windows::CommandPaletteEntry> command_search_entries();
  // Null until create().
  [[nodiscard]] vecto::ui::windows::CommandSearchPopup* popup() const noexcept { return command_search_; }

 private:
  void activate_command_search_scene(const vecto::core::Uuid& id);
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }
  void sync_panels() { shell_.sync_panels({}); }
  void show_status(const QString& message) { shell_.show_status(message); }
  void apply_layout() { shell_.apply_layout(); }

  DesktopShell& shell_;
  QWidget& window_;
  vecto::core::EditorServices& editor_;
  HeaderBar* header_{};
  ToolRail* tool_rail_{};
  vecto::ui::windows::CommandSearchPopup* command_search_{};
};

}  // namespace vecto_desktop
