#pragma once
// Command-line hooks that exist only in the vecto-desktop-harness build.
#include "desktop_harness_window.hpp"
#include <QtCore/QTemporaryDir>

namespace vecto_desktop {
// Returns a process exit status when an argument is unavailable on this platform.
[[nodiscard]] int harness_reject_unsupported(QApplication& application);
// Isolates QSettings for preference-writing smoke checks; false when that fails.
[[nodiscard]] bool harness_isolate_settings(QApplication& application,
                                            std::unique_ptr<QTemporaryDir>& recent_test_settings);
// True when the window runs an automated session (no close prompt or layout persistence).
[[nodiscard]] bool harness_smoke_window(QApplication& application);
// Writes every widget of the window (class, name, window geometry, visibility,
// enabled state, text, tool tip, accessible name), one per line, sorted, then the
// Tab focus order.
[[nodiscard]] bool harness_write_widget_tree(const QWidget& window, const QString& file);
// Schedules the requested smoke, stress, demo or diagnostic run; nonzero is a usage error.
[[nodiscard]] int harness_schedule(QApplication& application, DesktopHarnessWindow& window);
}  // namespace vecto_desktop
