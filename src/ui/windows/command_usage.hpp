#pragma once

#include <QtCore/QString>

class QAction;

namespace vecto::ui::windows {

// The usage history every command search ranks by, kept in the application settings.

// A key that stays the same between sessions: the object name, or the visible
// text for an action without one.
[[nodiscard]] QString command_usage_key(const QAction& action);

[[nodiscard]] qulonglong command_usage_count(const QString& key);
[[nodiscard]] qlonglong command_last_used(const QString& key);
void record_command_usage(const QString& key);

// Counts every trigger of `action` from now on. A shared action is only counted
// once, however many searches list it.
void track_command_usage(QAction& action);

}  // namespace vecto::ui::windows
