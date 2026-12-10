#pragma once
#include "crash_reporter.hpp"

#include <QtCore/QString>
#include <functional>
#include <vector>

class QWidget;

namespace vecto::ui::windows {
// Tells the user that earlier sessions ended unexpectedly and where their reports are.
// With `restore_backup`, also offers File › Restore from Backup.
void show_crash_notice(QWidget* parent, const std::vector<CrashReporter::Ending>& endings, const QString& directory,
                       const std::function<void()>& restore_backup = {});
}  // namespace vecto::ui::windows
