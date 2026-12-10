#pragma once
#include <QtCore/QString>
#include <functional>

class QWidget;
class QMenu;

namespace vecto::ui::windows {
void install_hotkey_context(QWidget* widget, std::function<QString()> command);
void install_hotkey_menu_context(QMenu* menu);
// Discover command controls throughout the owned UI, including panels opened later.
void install_hotkey_command_surface(QWidget* root, std::function<bool()> can_trigger);
void edit_hotkey(QWidget* parent, const QString& id);
}  // namespace vecto::ui::windows
