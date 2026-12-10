#include "file_browser_support.hpp"

#include "ui_icons.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QSettings>
#include <QtCore/QStorageInfo>
#include <QtGui/QGuiApplication>

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
#include <unistd.h>
#endif

namespace vecto::ui::windows::file_browser {

QIcon lucide(QStringView name, QByteArray color) {
  return ui_icon(name, {16, 16}, color, qApp->devicePixelRatio());
}

QString clean_path(const QString& path) {
  return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool same_path(const QString& a, const QString& b) {
#ifdef Q_OS_WIN
  return a.compare(b, Qt::CaseInsensitive) == 0;
#else
  return a == b;
#endif
}

void remove_path(QStringList& paths, const QString& path) {
  paths.removeIf([&path](const QString& entry) { return same_path(entry, path); });
}

QString folder_label(const QString& path) {
  const QString name = QFileInfo(path).fileName();
  return name.isEmpty() ? QDir::toNativeSeparators(path) : name;
}

QString expand_user_path(QString text) {
  text = QDir::fromNativeSeparators(text.trimmed());
  if (text == QStringLiteral("~") || text.startsWith(QStringLiteral("~/")))
    text.replace(0, 1, QDir::homePath());
  return text;
}

static bool network_volume(const QStorageInfo& volume) {
#ifdef Q_OS_WIN
  const QString device = QString::fromLocal8Bit(volume.device());
  return device.startsWith(QStringLiteral("\\\\")) && !device.startsWith(QStringLiteral("\\\\?\\"));
#else
  static const QSet<QByteArray> network{"nfs", "nfs4", "cifs", "smb3", "smbfs", "9p", "afs",
      "ceph", "glusterfs", "davfs", "fuse.davfs", "fuse.sshfs", "fuse.rclone", "sshfs"};
  return network.contains(volume.fileSystemType());
#endif
}

static bool hidden_volume(const QStorageInfo& volume) {
#ifdef Q_OS_WIN
  Q_UNUSED(volume);
  return false;
#else
  static const QSet<QByteArray> pseudo{"tmpfs", "devtmpfs", "squashfs", "overlay", "efivarfs",
      "ramfs", "autofs", "proc", "sysfs", "fuse.portal", "fuse.gvfsd-fuse", "nsfs", "tracefs",
      "debugfs", "securityfs", "pstore", "bpf", "configfs", "fusectl", "hugetlbfs", "mqueue"};
  if (pseudo.contains(volume.fileSystemType())) return true;
  const QString root = volume.rootPath();
  for (const auto* prefix : {"/snap", "/boot", "/sys", "/proc", "/dev", "/var/lib", "/System",
                             "/private"}) {
    if (root.startsWith(QLatin1String(prefix))) return true;
  }
  return root.startsWith(QStringLiteral("/run/")) && !root.startsWith(QStringLiteral("/run/media/"));
#endif
}

static QString volume_label(const QStorageInfo& volume) {
  const QString root = volume.rootPath();
#ifdef Q_OS_WIN
  const QString name = volume.name().isEmpty()
      ? (network_volume(volume) ? QStringLiteral("Network Drive") : QStringLiteral("Local Disk"))
      : volume.name();
  return QStringLiteral("%1 (%2)").arg(name, root.left(2));
#else
  if (root == QStringLiteral("/")) return QStringLiteral("File System");
  const QString name = volume.name();
  return name.isEmpty() ? folder_label(root) : name;
#endif
}

void collect_volumes(std::vector<Place>& drives, std::vector<Place>& network) {
  for (const auto& volume : QStorageInfo::mountedVolumes()) {
    if (!volume.isValid() || !volume.isReady() || hidden_volume(volume)) continue;
    const bool remote = network_volume(volume);
    (remote ? network : drives).push_back({volume_label(volume), clean_path(volume.rootPath()),
                                           remote ? u"server" : u"hard-drive"});
  }
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
  // GVfs exposes browsed SMB/SFTP/WebDAV shares below one FUSE mount.
  const QDir gvfs(QStringLiteral("/run/user/%1/gvfs").arg(getuid()));
  for (const auto& share : gvfs.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    network.push_back({share.fileName(), share.absoluteFilePath(), u"server"});
#endif
}

QStringList recent_folders() {
  QSettings settings;
  QStringList folders;
  auto add = [&folders](const QString& path) {
    if (path.isEmpty() || !QFileInfo(path).isDir()) return;
    const QString cleaned = clean_path(path);
    remove_path(folders, cleaned);
    folders.push_back(cleaned);
  };
  for (const auto& folder : settings.value(kRecentKey).toStringList()) add(folder);
  // Seed from File > Open Recent until the browser has its own history.
  if (!settings.contains(kRecentKey)) {
    for (const auto& file : settings.value(QStringLiteral("files/recentDocuments")).toStringList())
      add(QFileInfo(file).absolutePath());
  }
  return folders.mid(0, kRecentLimit);
}

QStringList patterns_of(const QString& filter) {
  static const QRegularExpression group(QStringLiteral("\\(([^)]*)\\)"));
  const auto match = group.match(filter);
  const QString list = match.hasMatch() ? match.captured(1) : filter;
  return list.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

void remember_folder(const QString& folder) {
  QSettings settings;
  settings.setValue(kLastFolderKey, folder);
  QStringList folders = settings.value(kRecentKey).toStringList();
  remove_path(folders, folder);
  folders.prepend(folder);
  while (folders.size() > kRecentLimit) folders.removeLast();
  settings.setValue(kRecentKey, folders);
}

}  // namespace vecto::ui::windows::file_browser
