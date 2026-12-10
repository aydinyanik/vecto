#include "font_manager_network_win.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
namespace vecto::ui::windows::font_manager_internal {
namespace {
std::uint16_t be16(const QByteArray& bytes, qsizetype offset) {
  const auto* data = reinterpret_cast<const unsigned char*>(bytes.constData() + offset);
  return static_cast<std::uint16_t>((data[0] << 8u) | data[1]);
}

std::uint32_t be32(const QByteArray& bytes, qsizetype offset) {
  const auto* data = reinterpret_cast<const unsigned char*>(bytes.constData() + offset);
  return (static_cast<std::uint32_t>(data[0]) << 24u) |
      (static_cast<std::uint32_t>(data[1]) << 16u) |
      (static_cast<std::uint32_t>(data[2]) << 8u) | data[3];
}

bool exact_https(const QUrl& url) {
  return url.isValid() && url.scheme() == QStringLiteral("https") &&
      url.userInfo().isEmpty() && (url.port(-1) == -1 || url.port() == 443) &&
      url.fragment().isEmpty();
}

}  // namespace
HttpResult bounded_https_get(const QString& url, std::uint64_t maximum_bytes,
    bool font_payload, const std::atomic_bool& canceled, FontTransferProgress progress) {
  const HttpsRequest request{url, font_payload
      ? "font/woff2, font/ttf, font/otf, application/octet-stream" : "application/json",
      "Vecto Font Manager/1.0", [font_payload](const QString& value) {
        return allowed_font_manager_url(value, font_payload);
      }};
  auto result = windows::bounded_https_get(request, maximum_bytes, canceled,
      [progress](auto bytes, auto total) { if (progress) progress("download", bytes, total); });
  if (result.ok() && font_payload && result.content_type != "font/ttf" &&
      result.content_type != "font/otf" && result.content_type != "font/woff2" &&
      result.content_type != "application/octet-stream") {
    result.error = "The provider returned content that was not a supported font asset.";
    result.bytes.clear();
  }
  return result;
}

bool allowed_font_manager_url(const QString& value, bool font_payload) {
  const QUrl url(value, QUrl::StrictMode);
  if (!exact_https(url)) return false;
  const QString host = url.host().toLower();
  const QString path = url.path();
  if (!font_payload) {
    if (host == QStringLiteral("api.fontsource.org")) {
      if (!url.query().isEmpty()) return false;
      static const QRegularExpression endpoint(
          QStringLiteral("^/v1/(?:fonts(?:/[a-z0-9]+(?:-[a-z0-9]+)*)?|version/[a-z0-9]+(?:-[a-z0-9]+)*|variable/[a-z0-9]+(?:-[a-z0-9]+)*)$"));
      return endpoint.match(path).hasMatch();
    }
    return host == QStringLiteral("www.googleapis.com") &&
        path == QStringLiteral("/webfonts/v1/webfonts") && !url.query().isEmpty();
  }
  if (host == QStringLiteral("fonts.gstatic.com")) {
    if (!url.query().isEmpty()) return false;
    static const QRegularExpression google(
        QStringLiteral("^/s/(?:[A-Za-z0-9_-]+/)+[A-Za-z0-9_-]+\\.(?:ttf|otf)$"));
    return google.match(path).hasMatch();
  }
  if (host == QStringLiteral("cdn.jsdelivr.net")) {
    if (!url.query().isEmpty()) return false;
    static const QRegularExpression fontsource(
        QStringLiteral("^/fontsource/fonts/[a-z0-9]+(?:-[a-z0-9]+)*(?::vf)?@(?:latest|[0-9]+\\.[0-9]+\\.[0-9]+(?:\\.[0-9]+)?)/[a-z0-9]+(?:-[a-z0-9]+)*-(?:[1-9][0-9]{0,2}-(?:normal|italic)|(?:wght|standard|full)-(?:normal|italic))\\.(?:ttf|woff2)$"));
    return fontsource.match(path).hasMatch();
  }
  return false;
}

QString opaque_id(QStringView prefix, const QByteArray& material) {
  const auto hash = QCryptographicHash::hash(material, QCryptographicHash::Sha256)
      .toHex().left(32);
  return prefix.toString() + u'-' + QString::fromLatin1(hash);
}

bool supported_font_bytes(const QByteArray& bytes, bool allow_woff2, QString* format) {
  if (bytes.size() < 12) return false;
  const std::uint32_t signature = be32(bytes, 0);
  if (signature == 0x774f4632u) {
    if (!allow_woff2 || bytes.size() < 48 || be32(bytes, 8) !=
        static_cast<std::uint32_t>(bytes.size())) return false;
    if (format) *format = QStringLiteral("woff2");
    return true;
  }
  const bool ttf = signature == 0x00010000u || signature == 0x74727565u ||
      signature == 0x74797031u;
  const bool otf = signature == 0x4f54544fu;
  if (!ttf && !otf) return false;
  const std::uint16_t tables = be16(bytes, 4);
  if (tables == 0 || tables > 256 || 12ll + 16ll * tables > bytes.size()) return false;
  for (std::uint16_t index = 0; index < tables; ++index) {
    const qsizetype entry = 12 + static_cast<qsizetype>(index) * 16;
    const std::uint32_t offset = be32(bytes, entry + 8);
    const std::uint32_t length = be32(bytes, entry + 12);
    if (offset > static_cast<std::uint32_t>(bytes.size()) ||
        length > static_cast<std::uint32_t>(bytes.size()) - offset) return false;
  }
  if (format) *format = otf ? QStringLiteral("otf") : QStringLiteral("ttf");
  return true;
}

}  // namespace vecto::ui::windows::font_manager_internal
