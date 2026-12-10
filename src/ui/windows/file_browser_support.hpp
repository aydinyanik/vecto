#pragma once

#include <QtCore/QFileInfo>
#include <QtCore/QMimeDatabase>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGui/QAbstractFileIconProvider>
#include <QtGui/QIcon>

#include <vector>

// Shared helpers for FileBrowserDialog: locations, recent folders and icons.
namespace vecto::ui::windows::file_browser {

inline const QString kBookmarksKey = QStringLiteral("fileBrowser/bookmarks");
inline const QString kRecentKey = QStringLiteral("fileBrowser/recentFolders");
inline const QString kLastFolderKey = QStringLiteral("fileBrowser/lastFolder");
inline constexpr qsizetype kRecentLimit = 10;

QIcon lucide(QStringView name, QByteArray color = QByteArrayLiteral("#B8BAB4"));
QString clean_path(const QString& path);
bool same_path(const QString& a, const QString& b);
void remove_path(QStringList& paths, const QString& path);
QString folder_label(const QString& path);
QString expand_user_path(QString text);
// Wildcard patterns from one Qt filter entry, e.g. "SVG (*.svg *.svgz)".
QStringList patterns_of(const QString& filter);

struct Place {
  QString label;
  QString path;
  QStringView icon;
};

// Mounted local drives and network shares worth showing in the sidebar.
void collect_volumes(std::vector<Place>& drives, std::vector<Place>& network);
QStringList recent_folders();
void remember_folder(const QString& folder);

class LucideFileIcons final : public QAbstractFileIconProvider {
 public:
  QIcon icon(IconType type) const override {
    switch (type) {
      case Drive: return drive_;
      case Network: return network_;
      case Folder: return folder_;
      default: return file_;
    }
  }
  QIcon icon(const QFileInfo& info) const override {
    if (info.isRoot()) return drive_;
    if (info.isDir()) return folder_;
    static const QSet<QString> images{QStringLiteral("png"), QStringLiteral("jpg"),
        QStringLiteral("jpeg"), QStringLiteral("webp"), QStringLiteral("bmp"),
        QStringLiteral("gif"), QStringLiteral("svg"), QStringLiteral("svgz")};
    const QString suffix = info.suffix().toLower();
    if (suffix == QStringLiteral("vecto")) return document_;
    if (images.contains(suffix)) return image_;
    return file_;
  }
  // Qt's default reads each listed file's contents on the UI thread to name its
  // type; the extension names it without touching the file.
  QString type(const QFileInfo& info) const override {
    if (!info.isFile()) return QAbstractFileIconProvider::type(info);
    const auto mime = QMimeDatabase().mimeTypeForFile(info, QMimeDatabase::MatchExtension);
    return mime.comment().isEmpty() ? mime.name() : mime.comment();
  }

 private:
  QIcon drive_ = lucide(u"hard-drive");
  QIcon network_ = lucide(u"server");
  QIcon folder_ = lucide(u"folder", QByteArrayLiteral("#C9955E"));
  QIcon file_ = lucide(u"file");
  QIcon document_ = lucide(u"file-text", QByteArrayLiteral("#E48A3A"));
  QIcon image_ = lucide(u"image");
};

}  // namespace vecto::ui::windows::file_browser
