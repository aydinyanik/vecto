#include "../windows/font_manager_platform.hpp"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtGui/QDesktopServices>
#include <QtGui/QFontDatabase>
#include <QtCore/QUrl>
#include <fontconfig/fontconfig.h>
#include <map>
#include <mutex>

namespace vecto::ui::windows::font_manager_internal {
namespace {
std::mutex font_mutex;
std::map<QString, int> application_fonts;
}

QString user_fonts_directory() {
  return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
      QStringLiteral("/fonts/Vecto");
}

bool register_user_font(const QString& destination, const QString&, const QString&,
    const QString&, QString* registration, QString* error) {
  std::lock_guard lock(font_mutex);
  const int id = QFontDatabase::addApplicationFont(destination);
  if (id < 0) {
    *error = QStringLiteral("The font system rejected the font; the staged file was rolled back.");
    return false;
  }
  if (!FcInitReinitialize()) {
    QFontDatabase::removeApplicationFont(id);
    *error = QStringLiteral("Fontconfig could not refresh the current-user font directory.");
    return false;
  }
  application_fonts[destination] = id;
  *registration = QStringLiteral("fontconfig-user");
  return true;
}

bool remove_user_font(const QString& path, const QString&, QString* error) {
  std::lock_guard lock(font_mutex);
  // Receipts may only remove standalone files in Vecto's per-user font directory.
  const QFileInfo info(path);
  if (info.isSymLink() || info.absolutePath() != QDir(user_fonts_directory()).absolutePath()) {
    *error = QStringLiteral("The font receipt points outside Vecto's current-user font directory.");
    return false;
  }
  if (!QFile::remove(path)) {
    *error = QStringLiteral("The installed font file could not be removed.");
    return false;
  }
  const auto found = application_fonts.find(path);
  if (found != application_fonts.end()) {
    QFontDatabase::removeApplicationFont(found->second);
    application_fonts.erase(found);
  }
  return true;
}

// Selects the item through the freedesktop FileManager1 service when a file
// manager provides it; otherwise opens the containing folder.
bool reveal_font_file(const QString& path, QString* error) {
  QProcess show;
  show.start(QStringLiteral("dbus-send"),
             {QStringLiteral("--session"), QStringLiteral("--print-reply"),
              QStringLiteral("--dest=org.freedesktop.FileManager1"), QStringLiteral("--type=method_call"),
              QStringLiteral("/org/freedesktop/FileManager1"), QStringLiteral("org.freedesktop.FileManager1.ShowItems"),
              QStringLiteral("array:string:%1").arg(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)
                                                             .replace(QLatin1Char(','), QStringLiteral("%2C"))),
              QStringLiteral("string:")});
  if (show.waitForFinished(2000) && show.exitStatus() == QProcess::NormalExit && show.exitCode() == 0) return true;
  if (show.state() != QProcess::NotRunning) show.kill();
  if (QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()))) return true;
  *error = QStringLiteral("The file manager could not open the selected font's folder.");
  return false;
}

void notify_fonts_changed() {
  std::lock_guard lock(font_mutex);
  FcInitReinitialize();
}
}  // namespace vecto::ui::windows::font_manager_internal
