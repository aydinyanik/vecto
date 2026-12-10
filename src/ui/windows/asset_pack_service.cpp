#include "asset_pack_service.hpp"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QUrl>
#include <QtCore/QXmlStreamReader>
#include <QtCore/QXmlStreamWriter>
#include <cmath>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
constexpr auto kApi = "https://api.github.com/repos/twbs/icons";
constexpr auto kRaw = "https://raw.githubusercontent.com/twbs/icons/";
constexpr auto kSvgNamespace = "http://www.w3.org/2000/svg";
bool hash_valid(const QString& value) {
  static const QRegularExpression pattern("^[a-f0-9]{40}$");
  return pattern.match(value).hasMatch();
}
bool key_valid(const QString& value) {
  static const QRegularExpression pattern("^[a-z0-9]+(?:-[a-z0-9]+)*$");
  return value.size() <= 160 && pattern.match(value).hasMatch();
}
bool allowed_url(const QString& value) {
  const QUrl url(value, QUrl::StrictMode);
  if (!url.isValid() || url.scheme() != "https" || !url.userInfo().isEmpty() ||
      !url.query().isEmpty() || !url.fragment().isEmpty() || (url.port(-1) != -1 && url.port() != 443)) return false;
  if (url.host() == "api.github.com") {
    static const QRegularExpression path(
        "^/repos/twbs/icons/(?:releases/latest|git/(?:ref/tags/[A-Za-z0-9._-]+|(?:tags|trees)/[a-f0-9]{40}))$");
    return path.match(url.path()).hasMatch();
  }
  if (url.host() == "raw.githubusercontent.com") {
    static const QRegularExpression path("^/twbs/icons/[a-f0-9]{40}/(?:bootstrap-icons\\.svg|LICENSE)$");
    return path.match(url.path()).hasMatch();
  }
  return false;
}
QByteArray get(const QString& url, std::uint64_t maximum, const std::atomic_bool& canceled,
    HttpProgress progress = {}) {
  auto result = bounded_https_get({url, "application/json, image/svg+xml, text/plain", "Vecto Assets/1.0", allowed_url},
      maximum, canceled, std::move(progress));
  if (!result.ok()) throw std::runtime_error(result.error.toStdString());
  return result.bytes;
}
QJsonObject json(const QString& path, const std::atomic_bool& canceled) {
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(get(QString::fromLatin1(kApi) + path, 4 * 1024 * 1024, canceled), &error);
  if (error.error != QJsonParseError::NoError || !document.isObject())
    throw std::runtime_error("The upstream icon catalog response is invalid");
  return document.object();
}
void verify_blob(const QByteArray& bytes, const std::string& expected) {
  QCryptographicHash hash(QCryptographicHash::Sha1);
  hash.addData(QByteArray("blob ") + QByteArray::number(bytes.size()) + QByteArray(1, '\0'));
  hash.addData(bytes);
  if (hash.result().toHex().toStdString() != expected)
    throw std::runtime_error("Icon pack integrity check failed; the installed library was kept");
}
void validate_artwork_element(const QXmlStreamReader& xml) {
  static const QSet<QString> elements{"g", "path", "rect", "circle", "ellipse", "line", "polyline", "polygon"};
  static const QSet<QString> attributes{"d", "fill", "fill-rule", "clip-rule", "stroke", "stroke-width",
      "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "opacity", "fill-opacity", "stroke-opacity",
      "transform", "x", "y", "x1", "x2", "y1", "y2", "width", "height", "rx", "ry", "r", "cx", "cy", "points", "id", "class"};
  if (xml.namespaceUri() != QLatin1String(kSvgNamespace) || !elements.contains(xml.name().toString()))
    throw std::runtime_error("The upstream icon sprite contains unsupported artwork");
  for (const auto& attribute : xml.attributes()) {
    if (!attribute.namespaceUri().isEmpty() || !attributes.contains(attribute.name().toString()) ||
        ((attribute.name() == u"fill" || attribute.name() == u"stroke") && attribute.value().contains(u'(')))
      throw std::runtime_error("The upstream icon is not self-contained vector artwork");
  }
}
}  // namespace

application::AssetPackRelease bootstrap_icon_catalog_entry() {
  application::AssetPackRelease result;
  result.id = "bootstrap";
  result.name = "Bootstrap Icons";
  result.website = "https://icons.getbootstrap.com/";
  result.repository = "https://github.com/twbs/icons";
  result.license_id = "MIT";
  return result;
}

application::AssetPackRelease resolve_bootstrap_icons(const std::atomic_bool& canceled) {
  auto result = bootstrap_icon_catalog_entry();
  const auto release = json("/releases/latest", canceled);
  const auto tag = release.value("tag_name").toString();
  static const QRegularExpression tag_pattern("^[A-Za-z0-9._-]{1,100}$");
  if (!tag_pattern.match(tag).hasMatch() || release.value("draft").toBool() || release.value("prerelease").toBool())
    throw std::runtime_error("The upstream release has no supported stable tag");
  auto object = json("/git/ref/tags/" + tag, canceled).value("object").toObject();
  if (object.value("type").toString() == "tag") {
    const auto sha = object.value("sha").toString();
    if (!hash_valid(sha)) throw std::runtime_error("Invalid upstream tag identity");
    object = json("/git/tags/" + sha, canceled).value("object").toObject();
  }
  const auto revision = object.value("sha").toString();
  if (object.value("type").toString() != "commit" || !hash_valid(revision))
    throw std::runtime_error("Could not resolve the exact upstream commit");
  const auto root = json("/git/trees/" + revision, canceled);
  if (root.value("truncated").toBool()) throw std::runtime_error("Incomplete upstream icon catalog");
  QString icons_tree;
  for (const auto& entry : root.value("tree").toArray()) {
    const auto item = entry.toObject();
    const auto path = item.value("path").toString();
    const auto sha = item.value("sha").toString();
    if (!hash_valid(sha)) throw std::runtime_error("Invalid upstream file identity");
    if (path == "icons" && item.value("type").toString() == "tree") icons_tree = sha;
    if (path == "bootstrap-icons.svg" || path == "LICENSE") {
      const auto size = item.value("size").toInteger();
      if (item.value("type").toString() != "blob" || size <= 0 || size > 16 * 1024 * 1024)
        throw std::runtime_error("Invalid upstream icon payload size");
      result.download_bytes += static_cast<std::uint64_t>(size);
      if (path == "bootstrap-icons.svg") result.source_git_hash = sha.toStdString();
      else result.license_git_hash = sha.toStdString();
    }
  }
  if (icons_tree.isEmpty() || result.source_git_hash.empty() || result.license_git_hash.empty())
    throw std::runtime_error("The upstream release is missing its sprite, artwork or license");
  const auto icons = json("/git/trees/" + icons_tree, canceled);
  if (icons.value("truncated").toBool()) throw std::runtime_error("Incomplete upstream icon count");
  for (const auto& entry : icons.value("tree").toArray()) {
    const auto item = entry.toObject();
    const auto path = item.value("path").toString();
    if (item.value("type").toString() == "blob" && path.endsWith(".svg") && key_valid(path.chopped(4))) ++result.asset_count;
  }
  if (result.asset_count == 0 || result.asset_count > 20000) throw std::runtime_error("Invalid upstream icon count");
  result.version = tag.toStdString();
  result.revision = revision.toStdString();
  result.source_url = (QString::fromLatin1(kRaw) + revision + "/bootstrap-icons.svg").toStdString();
  result.license_url = (QString::fromLatin1(kRaw) + revision + "/LICENSE").toStdString();
  return result;
}

PreparedIconPack prepare_bootstrap_icons(const application::AssetPackRelease& release,
    const QByteArray& sprite, const QByteArray& license, std::stop_token stop) {
  if (release.id != "bootstrap" || sprite.isEmpty() || sprite.size() > 16 * 1024 * 1024 ||
      license.isEmpty() || license.size() > 1024 * 1024 ||
      static_cast<std::uint64_t>(sprite.size() + license.size()) != release.download_bytes)
    throw std::runtime_error("Incomplete Bootstrap Icons payload");
  verify_blob(sprite, release.source_git_hash);
  verify_blob(license, release.license_git_hash);
  PreparedIconPack result;
  result.pack.release = release;
  result.pack.source_sha256 = QCryptographicHash::hash(sprite, QCryptographicHash::Sha256).toHex().toStdString();
  result.pack.retrieved_at = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
  result.pack.license_text = license.toStdString();
  QXmlStreamReader xml(sprite);
  while (!xml.atEnd() && !xml.isStartElement()) {
    xml.readNext();
    if (xml.isDTD()) throw std::runtime_error("Icon sprites must not contain a document type");
  }
  if (xml.name() != u"svg" || xml.namespaceUri() != QLatin1String(kSvgNamespace))
    throw std::runtime_error("The icon sprite has no SVG root");
  QSet<QString> keys;
  while (xml.readNextStartElement()) {
    if (stop.stop_requested()) throw std::runtime_error("Icon pack operation cancelled");
    if (xml.name() != u"symbol") throw std::runtime_error("The upstream sprite has an unsupported structure");
    for (const auto& attribute : xml.attributes()) {
      if (!attribute.namespaceUri().isEmpty() || (attribute.name() != u"id" && attribute.name() != u"class" && attribute.name() != u"viewBox"))
        throw std::runtime_error("The upstream symbol has unsupported inherited appearance");
    }
    const auto key = xml.attributes().value("id").toString();
    const auto viewbox = xml.attributes().value("viewBox").toString();
    const auto dimensions = viewbox.split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
    if (!key_valid(key) || keys.contains(key) || dimensions.size() != 4)
      throw std::runtime_error("Invalid or duplicate icon identity/viewBox");
    for (int index = 0; index < 4; ++index) {
      bool ok{};
      const auto value = dimensions[index].toDouble(&ok);
      if (!ok || !std::isfinite(value) || std::abs(value) > 8192 || (index >= 2 && value <= 0))
        throw std::runtime_error("Invalid icon viewBox dimensions");
    }
    keys.insert(key);
    QByteArray svg;
    QXmlStreamWriter writer(&svg);
    writer.writeStartElement("svg");
    writer.writeDefaultNamespace(kSvgNamespace);
    writer.writeAttribute("viewBox", viewbox);
    writer.writeAttribute("width", dimensions[2]);
    writer.writeAttribute("height", dimensions[3]);
    int depth = 1;
    while (depth && !xml.atEnd()) {
      xml.readNext();
      if (xml.isStartElement()) { ++depth; validate_artwork_element(xml); }
      if (xml.isEndElement()) --depth;
      if (xml.isDTD() || xml.isEntityReference()) throw std::runtime_error("Unsupported icon entity");
      if (depth) writer.writeCurrentToken(xml);
    }
    writer.writeEndElement();
    const bool filled = key.endsWith("-fill");
    result.icons.push_back({key.toStdString(), svg.toStdString(), (filled ? key.chopped(5) : key).toStdString(), filled ? "Filled" : "Outline"});
    if (result.icons.size() > release.asset_count) throw std::runtime_error("The icon count differs from the pinned release");
  }
  while (!xml.atEnd()) xml.readNext();
  if (xml.hasError() || result.icons.size() != release.asset_count)
    throw std::runtime_error("Incomplete or invalid icon sprite");
  return result;
}

PreparedIconPack download_bootstrap_icons(const application::AssetPackRelease& release,
    const std::atomic_bool& canceled, std::stop_token stop, PackTransferProgress progress) {
  const auto sprite = get(QString::fromStdString(release.source_url), 16 * 1024 * 1024, canceled,
      [progress](auto bytes, auto total) { if (progress) progress("Downloading artwork", bytes, total); });
  const auto license = get(QString::fromStdString(release.license_url), 1024 * 1024, canceled,
      [progress](auto bytes, auto total) { if (progress) progress("Downloading license", bytes, total); });
  if (progress) progress("Checking integrity and preparing icons", 0, std::nullopt);
  return prepare_bootstrap_icons(release, sprite, license, stop);
}
}  // namespace vecto::ui::windows
