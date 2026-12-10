#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

class QWidget;

namespace vecto::ui::windows {

// Application-owned file browser used instead of the platform/Qt widget dialog.
// A sidebar lists system locations, drives and network mounts, bookmarks and
// recent folders; all icons come from the shared Lucide icon set.
enum class FileBrowserMode { open, open_many, save, folder };

struct FileBrowserRequest {
  FileBrowserMode mode = FileBrowserMode::open;
  QString title;
  QString filters;         // Qt filter syntax: "Vecto (*.vecto);;SVG (*.svg)".
  QString current_path;    // Current document or start folder; shown as a quick location.
  QString suggested_name;  // Save only.
  bool confirm_overwrite = true;
};

// Returns the chosen absolute path, or an empty string when cancelled.
QString run_file_browser(QWidget* parent, const FileBrowserRequest& request);
// FileBrowserMode::open_many: every chosen file, or empty when cancelled.
QStringList run_file_browser_files(QWidget* parent, const FileBrowserRequest& request);

}  // namespace vecto::ui::windows
