#include "asset_pack_service.hpp"
#include "asset_pack_archive.hpp"
#include "asset_pack_artwork.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QUrl>
#include <algorithm>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
constexpr auto themify_url = "https://themify.me/files/themify-icons-font/themify-icons-font.zip";
constexpr auto ofl_url = "https://raw.githubusercontent.com/spdx/license-list-data/v3.28.0/text/OFL-1.1.txt";
constexpr auto cc_by_url = "https://raw.githubusercontent.com/spdx/license-list-data/v3.28.0/text/CC-BY-4.0.txt";
const application::IconPackSource& source_for(const std::string& id) {
  const auto sources = application::icon_pack_sources();
  const auto found = std::ranges::find_if(sources, [&](const auto& source) { return source.id == id; });
  if (found == sources.end()) throw std::invalid_argument("This icon family is not in the redistributable catalog");
  return *found;
}
application::AssetPackRelease entry(const application::IconPackSource& source) {
  application::AssetPackRelease release;
  release.id = source.id; release.name = source.name; release.website = source.website;
  release.repository = source.repository; release.license_id = source.license_id;
  return release;
}
bool allowed(const application::IconPackSource& source, const QString& text) {
  const QUrl url(text, QUrl::StrictMode);
  if (!url.isValid() || url.scheme() != "https" || !url.userInfo().isEmpty() ||
      !url.query().isEmpty() || !url.fragment().isEmpty() || (url.port(-1) != -1 && url.port() != 443)) return false;
  if (source.npm_package[0] && url.host() == "registry.npmjs.org") {
    const QString prefix = '/' + QString::fromUtf8(source.npm_package);
    return url.path() == prefix + "/latest" || (url.path().startsWith(prefix + "/-/") &&
        url.path().endsWith(".tgz") && !url.path().contains(".."));
  }
  if (std::string_view(source.id) == "themify") return text == QLatin1String(themify_url) || text == QLatin1String(ofl_url);
  if (std::string_view(source.id) == "font-awesome") return text == QLatin1String(cc_by_url);
  if (std::string_view(source.id) == "fluent" && url.host() == "raw.githubusercontent.com") {
    static const QRegularExpression pattern("^/microsoft/fluentui-system-icons/[a-f0-9]{40}/(?:LICENSE|NOTICE)$");
    return pattern.match(url.path()).hasMatch();
  }
  return false;
}
QByteArray get(const application::IconPackSource& source, const QString& url, std::uint64_t maximum,
    const std::atomic_bool& canceled, HttpProgress progress = {}) {
  const auto response = bounded_https_get({url, "application/json, application/octet-stream, text/plain", "Vecto Assets/1.0",
      [&source](const auto& candidate) { return allowed(source, candidate); }}, maximum, canceled, std::move(progress));
  if (!response.ok()) throw std::runtime_error(response.error.toStdString());
  return response.bytes;
}
std::string digest(const QByteArray& bytes, QCryptographicHash::Algorithm algorithm, const char* prefix) {
  return prefix + QCryptographicHash::hash(bytes, algorithm).toBase64().toStdString();
}
void verify(const application::AssetPackRelease& release, const QByteArray& bytes) {
  const auto& source = source_for(release.id);
  if (!allowed(source, QString::fromStdString(release.source_url)) || bytes.isEmpty() || bytes.size() > 64 * 1024 * 1024)
    throw std::runtime_error("Invalid icon package source or download size");
  const auto algorithm = release.source_integrity.starts_with("sha512-") ? QCryptographicHash::Sha512 : QCryptographicHash::Sha256;
  const auto prefix = algorithm == QCryptographicHash::Sha512 ? "sha512-" : "sha256-";
  if (release.source_integrity != digest(bytes, algorithm, prefix))
    throw std::runtime_error("Icon archive integrity check failed; the installed library was kept");
}
bool license_file(const QString& path, const std::string& id) {
  if (id == "themify") return path == "themify-icons/readme.txt";
  if (!path.startsWith("package/")) return false;
  const auto name = path.mid(8).toLower();
  return name == "license" || name == "license.txt" || name == "license.md" || name == "licence.md" ||
      name == "notice" || name == "notice.txt" || name == "copyright";
}
}  // namespace

std::vector<application::AssetPackRelease> icon_pack_catalog_entries() {
  std::vector<application::AssetPackRelease> result;
  for (const auto& source : application::icon_pack_sources()) result.push_back(entry(source));
  return result;
}

application::AssetPackRelease parse_npm_icon_release(const std::string& id, const QByteArray& bytes) {
  const auto& source = source_for(id);
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(bytes, &error);
  if (!source.npm_package[0] || bytes.size() > 4 * 1024 * 1024 || error.error != QJsonParseError::NoError || !document.isObject())
    throw std::runtime_error("Invalid upstream package metadata");
  const auto object = document.object(), dist = object.value("dist").toObject();
  const auto version = object.value("version").toString(), url = dist.value("tarball").toString();
  static const QRegularExpression version_pattern("^[0-9][A-Za-z0-9.+-]{0,99}$");
  static const QRegularExpression commit_pattern("^[a-f0-9]{40}$");
  const auto integrity = dist.value("integrity").toString();
  const auto decoded = QByteArray::fromBase64(integrity.mid(7).toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
  if (object.value("name").toString() != QLatin1String(source.npm_package) ||
      object.value("license").toString() != QLatin1String(source.package_license))
    throw std::runtime_error("The upstream package identity/license changed; this release is not offered for download");
  const auto unpacked = dist.value("unpackedSize").toInteger();
  if (!version_pattern.match(version).hasMatch() || !allowed(source, url) || !url.endsWith(".tgz") ||
      !integrity.startsWith("sha512-") || decoded.size() != 64 || decoded.toBase64() != integrity.mid(7).toLatin1() ||
      unpacked <= 0 || unpacked > 256 * 1024 * 1024)
    throw std::runtime_error("The upstream release has no supported immutable archive/digest");
  auto release = entry(source);
  release.version = version.toStdString(); release.source_url = url.toStdString();
  release.source_integrity = integrity.toStdString(); release.unpacked_bytes = static_cast<std::uint64_t>(unpacked);
  const auto commit = object.value("gitHead").toString();
  release.revision = commit_pattern.match(commit).hasMatch() ? commit.toStdString() : release.source_integrity;
  release.license_url = release.source_url;  // Full license/notice files inside this integrity-pinned package.
  return release;
}

application::AssetPackRelease resolve_icon_pack(const std::string& id, const std::atomic_bool& canceled) {
  if (id == "bootstrap") return resolve_bootstrap_icons(canceled);
  const auto& source = source_for(id);
  if (id == "themify") {
    auto release = entry(source);
    // This official distribution has no version API. Pin its actual content,
    // rather than assigning a mirror version or inventing an upstream commit.
    const auto archive = get(source, themify_url, 64 * 1024 * 1024, canceled);
    release.source_url = themify_url; release.license_url = ofl_url;
    release.source_integrity = digest(archive, QCryptographicHash::Sha256, "sha256-");
    release.revision = release.source_integrity; release.version = "Unversioned · " + QCryptographicHash::hash(archive, QCryptographicHash::Sha256).toHex().left(12).toStdString();
    release.download_bytes = static_cast<std::uint64_t>(archive.size());
    release.supplemental_license = get(source, ofl_url, 1024 * 1024, canceled).toStdString();
    std::stop_source stop;
    if (canceled.load()) stop.request_stop();
    return prepare_icon_archive(release, archive, stop.get_token()).pack.release;
  }
  auto release = parse_npm_icon_release(id, get(source, "https://registry.npmjs.org/" + QString::fromUtf8(source.npm_package) + "/latest",
      4 * 1024 * 1024, canceled));
  if (id == "fluent") {
    const auto root = "https://raw.githubusercontent.com/microsoft/fluentui-system-icons/" + QString::fromStdString(release.revision) + '/';
    release.license_url = (root + "LICENSE").toStdString();
    release.supplemental_license = get(source, root + "LICENSE", 1024 * 1024, canceled).toStdString() +
        "\n\nNOTICE\n" + get(source, root + "NOTICE", 1024 * 1024, canceled).toStdString();
  } else if (id == "font-awesome") {
    // The archive contains the attribution and full OFL/MIT texts, but only a
    // link to the artwork's CC-BY license. Retain that full text as well.
    release.supplemental_license = get(source, cc_by_url, 1024 * 1024, canceled).toStdString();
  }
  return release;
}

PreparedIconPack prepare_icon_archive(const application::AssetPackRelease& release, const QByteArray& bytes, std::stop_token stop) {
  verify(release, bytes);
  PreparedIconPack result;
  result.pack.release = release;
  result.pack.source_sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
  result.pack.retrieved_at = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
  result.pack.license_text = release.supplemental_license;
  std::uint64_t unpacked{};
  bool primary_license{};
  visit_icon_archive(bytes, release.id == "themify", stop, [&](const QString& path, const QByteArray& data) {
    unpacked += static_cast<std::uint64_t>(data.size());
    if (license_file(path, release.id)) {
      primary_license = true;
      if (data.isEmpty() || data.size() > 1024 * 1024) throw std::runtime_error("Invalid upstream license notice");
      result.pack.license_text += "\n\n" + path.toStdString() + "\n" + data.toStdString();
    }
    try {
      icon_pack_detail::append_svg_file(result, path, data);
      icon_pack_detail::append_javascript_file(result, path, data);
    } catch (const std::exception& error) {
      throw std::runtime_error(path.toStdString() + ": " + error.what());
    }
  });
  if (result.icons.empty() || (!primary_license && release.id != "fluent") || result.pack.license_text.empty() ||
      ((release.id == "fluent" || release.id == "themify" || release.id == "font-awesome") && release.supplemental_license.empty()) || result.pack.license_text.size() > 1024 * 1024)
    throw std::runtime_error("The upstream package is missing artwork or full license notices");
  QSet<QString> identities;
  std::uint64_t artwork{};
  for (const auto& icon : result.icons) {
    const auto key = QString::fromStdString(icon.key);
    artwork += icon.svg.size();
    if (identities.contains(key) || artwork > 128 * 1024 * 1024) throw std::runtime_error("Duplicate or oversized upstream icon catalog");
    identities.insert(key);
  }
  result.pack.release.download_bytes = static_cast<std::uint64_t>(bytes.size());
  result.pack.release.unpacked_bytes = unpacked;
  result.pack.release.asset_count = result.icons.size();
  return result;
}

PreparedIconPack download_icon_pack(const application::AssetPackRelease& release, const std::atomic_bool& canceled,
    std::stop_token stop, PackTransferProgress progress) {
  if (release.id == "bootstrap") return download_bootstrap_icons(release, canceled, stop, std::move(progress));
  const auto& source = source_for(release.id);
  const auto archive = get(source, QString::fromStdString(release.source_url), 64 * 1024 * 1024, canceled,
      [progress](auto bytes, auto total) { if (progress) progress("Downloading official icon package", bytes, total); });
  if (progress) progress("Checking integrity and preparing icon variants", 0, std::nullopt);
  return prepare_icon_archive(release, archive, stop);
}
}  // namespace vecto::ui::windows
