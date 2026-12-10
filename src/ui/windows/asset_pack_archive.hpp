#pragma once
#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <functional>
#include <stop_token>

namespace vecto::ui::windows {
using IconArchiveVisitor = std::function<void(const QString&, const QByteArray&)>;
// Visit regular files in memory; archive paths are never extracted to disk.
void visit_icon_archive(const QByteArray&, bool zip, std::stop_token, const IconArchiveVisitor&);
QByteArray inflate_asset_gzip(const QByteArray&, qsizetype limit, std::stop_token);
// Pinned optional-runtime downloads retain only selected regular files.
void visit_runtime_archive(const QByteArray&, bool zip, std::stop_token,
    const std::function<bool(const QString&)>& select, const IconArchiveVisitor&);
}  // namespace vecto::ui::windows
