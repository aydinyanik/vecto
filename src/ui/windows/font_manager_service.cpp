#include "font_manager_service.hpp"
#include "font_manager_network_win.hpp"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtCore/QUuid>
#include <QtGui/QFontDatabase>
#include <QtGui/QRawFont>

#include "font_manager_platform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <unordered_map>

namespace vecto::ui::windows {
namespace {
using application::FontAxis;
using application::FontFamilySummary;
using application::FontLicense;
using application::FontProvider;
using application::FontStyle;
using font_manager_internal::bounded_https_get;
using font_manager_internal::opaque_id;
using font_manager_internal::supported_font_bytes;

constexpr std::uint64_t kCatalogBytes = 8ull * 1024ull * 1024ull;
constexpr std::uint64_t kDetailBytes = 4ull * 1024ull * 1024ull;

QString clean(QString value, int maximum = 256) {
  value = value.normalized(QString::NormalizationForm_C).trimmed();
  if (value.isEmpty() || value.size() > maximum) return {};
  for (const QChar character : value)
    if (character.unicode() < 0x20 || (character.unicode() >= 0x7f &&
        character.unicode() <= 0x9f)) return {};
  return value;
}

std::vector<std::string> strings(const QJsonValue& value, int maximum = 64) {
  std::vector<std::string> result;
  if (!value.isArray()) return result;
  for (const auto item : value.toArray()) {
    const QString text = clean(item.toString(), 128);
    if (!text.isEmpty() && std::ranges::find(result, text.toStdString()) == result.end())
      result.push_back(text.toStdString());
    if (static_cast<int>(result.size()) >= maximum) break;
  }
  return result;
}

std::vector<std::uint16_t> weights(const QJsonValue& value) {
  std::vector<std::uint16_t> result;
  if (!value.isArray()) return result;
  for (const auto item : value.toArray()) {
    const int weight = item.toInt();
    if (weight >= 1 && weight <= 1000 &&
        std::ranges::find(result, static_cast<std::uint16_t>(weight)) == result.end())
      result.push_back(static_cast<std::uint16_t>(weight));
  }
  std::ranges::sort(result);
  return result;
}

std::vector<FontStyle> styles(const QJsonValue& value) {
  std::vector<FontStyle> result;
  if (!value.isArray()) return result;
  for (const auto item : value.toArray()) {
    const QString style = item.toString();
    const auto parsed = style == QStringLiteral("italic") ? FontStyle::italic : FontStyle::normal;
    if ((style == QStringLiteral("normal") || style == QStringLiteral("italic")) &&
        std::ranges::find(result, parsed) == result.end()) result.push_back(parsed);
  }
  return result;
}

FontLicense fontsource_license(const QString& raw, const QString& family,
                               const QString& source = QStringLiteral("Fontsource")) {
  const QString upper = raw.toUpper();
  QString name;
  QString identifier;
  if (upper == QStringLiteral("OFL-1.1")) { name = QStringLiteral("SIL Open Font License 1.1"); identifier = QStringLiteral("OFL-1.1"); }
  else if (upper == QStringLiteral("APACHE-2.0")) { name = QStringLiteral("Apache License 2.0"); identifier = QStringLiteral("Apache-2.0"); }
  else if (upper == QStringLiteral("UFL-1.0")) { name = QStringLiteral("Ubuntu Font License 1.0"); identifier = QStringLiteral("UFL-1.0"); }
  else if (upper == QStringLiteral("MIT")) { name = QStringLiteral("MIT License"); identifier = QStringLiteral("MIT"); }
  else { name = clean(raw, 128); }
  if (name.isEmpty()) name = QStringLiteral("License metadata unavailable");
  return {name.toStdString(), identifier.toStdString(),
      QStringLiteral("%1. Font metadata supplied by Fontsource; upstream source: %2.")
          .arg(family, source).toStdString(), !identifier.isEmpty()};
}

QString random_revision() {
  return QStringLiteral("catalog-") + QUuid::createUuid().toString(QUuid::Id128);
}

QString style_name(FontStyle style) {
  return style == FontStyle::italic ? QStringLiteral("Italic") : QStringLiteral("Normal");
}

bool safe_subset(const QString& value) {
  if (value.isEmpty() || value.size() > 128) return false;
  for (const QChar c : value)
    if (!(c.isLower() || c.isDigit() || c == u'-')) return false;
  return true;
}

struct ProviderRecord { QString id; QString label; QString root; };

std::vector<ProviderRecord> read_providers() {
  QSettings settings;
  std::vector<ProviderRecord> result;
  const int count = std::min(settings.beginReadArray(QStringLiteral("fontManager/localProviders")),
                             static_cast<int>(application::kMaximumFontManagerLocalProviders));
  for (int index = 0; index < count; ++index) {
    settings.setArrayIndex(index);
    ProviderRecord value{settings.value(QStringLiteral("id")).toString(),
                         settings.value(QStringLiteral("label")).toString(),
                         settings.value(QStringLiteral("root")).toString()};
    if (!value.id.isEmpty() && !clean(value.label, 128).isEmpty() &&
        QFileInfo(value.root).isDir()) result.push_back(std::move(value));
  }
  settings.endArray();
  return result;
}

void write_providers(const std::vector<ProviderRecord>& providers) {
  QSettings settings;
  settings.beginWriteArray(QStringLiteral("fontManager/localProviders"),
                           static_cast<int>(providers.size()));
  for (int index = 0; index < static_cast<int>(providers.size()); ++index) {
    settings.setArrayIndex(index);
    settings.setValue(QStringLiteral("id"), providers[index].id);
    settings.setValue(QStringLiteral("label"), providers[index].label);
    settings.setValue(QStringLiteral("root"), providers[index].root);
  }
  settings.endArray(); settings.sync();
}

QString slug(QString value) {
  value = value.normalized(QString::NormalizationForm_KD).toLower();
  value.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
  while (value.startsWith(u'-')) value.removeFirst();
  while (value.endsWith(u'-')) value.chop(1);
  return value;
}

QString font_key(const QString& family, const QString& style, int weight) {
  return family.toCaseFolded() + u'\x1f' + style.toCaseFolded() + u'\x1f' + QString::number(weight);
}

}  // namespace

class FontManagerService::Impl {
 public:
  enum class Source { fontsource, google, local };
  struct AssetPrivate {
    ManagedFontAsset value;
    Source source{Source::fontsource};
    QString locator;
    QString family;
    QString style_name;
    bool license_verified{};
  };
  struct FamilyPrivate {
    FontFamilySummary value;
    Source source{Source::fontsource};
    QString provider_key;
    QString local_root;
    std::vector<AssetPrivate> assets;
  };
  struct CatalogPrivate {
    QString revision;
    std::vector<FamilyPrivate> families;
    std::unordered_map<std::string, std::size_t> family_by_id;
    std::unordered_map<std::string, AssetPrivate> assets;
  };
  struct CacheEntry { QByteArray bytes; std::chrono::steady_clock::time_point expires; };

  mutable std::mutex mutex;
  CatalogPrivate catalog;
  std::unordered_map<std::string, CacheEntry> cache;

  QByteArray json(const QString& key, const QString& url, std::uint64_t limit,
                  bool force, const std::atomic_bool& canceled, QString* error) {
    const auto now = std::chrono::steady_clock::now();
    {
      std::scoped_lock lock(mutex);
      const auto found = cache.find(key.toStdString());
      if (!force && found != cache.end() && found->second.expires > now) return found->second.bytes;
    }
    const auto response = bounded_https_get(url, limit, false, canceled);
    if (!response.ok()) { *error = response.error; return {}; }
    QJsonParseError parse;
    QJsonDocument::fromJson(response.bytes, &parse);
    if (parse.error != QJsonParseError::NoError) {
      *error = QStringLiteral("The provider returned malformed JSON."); return {};
    }
    std::scoped_lock lock(mutex);
    cache[key.toStdString()] = {response.bytes, now + std::chrono::minutes(5)};
    const auto cached_bytes = [&] { std::uint64_t total{}; for (const auto& item : cache)
      total += static_cast<std::uint64_t>(item.second.bytes.size()); return total; };
    while (cache.size() > 128 || cached_bytes() > 32ull * 1024ull * 1024ull)
      cache.erase(cache.begin());
    return response.bytes;
  }

  std::optional<AssetPrivate> asset(const QString& revision, const QString& id) const {
    std::scoped_lock lock(mutex);
    if (catalog.revision != revision) return std::nullopt;
    const auto found = catalog.assets.find(id.toStdString());
    return found == catalog.assets.end() ? std::nullopt : std::optional{found->second};
  }
};

FontManagerService::FontManagerService() : impl_(std::make_unique<Impl>()) {}
FontManagerService::~FontManagerService() = default;

void FontManagerService::invalidate_catalog() {
  std::scoped_lock lock(impl_->mutex);
  impl_->cache.clear(); impl_->catalog = {};
}

ManagedFontCatalog FontManagerService::load_catalog(bool force_refresh,
                                                     const std::atomic_bool& canceled) {
  ManagedFontCatalog output; output.revision = random_revision();
  Impl::CatalogPrivate next; next.revision = output.revision;
  QString error;
  const QByteArray fs_bytes = impl_->json(QStringLiteral("fontsource-catalog"),
      QStringLiteral("https://api.fontsource.org/v1/fonts"), kCatalogBytes,
      force_refresh, canceled, &error);
  std::unordered_map<std::string, FontLicense> corroborated;
  if (!fs_bytes.isEmpty()) {
    const auto array = QJsonDocument::fromJson(fs_bytes).array();
    for (const auto entry : array) {
      if (next.families.size() >= application::kMaximumFontManagerFamilies) break;
      const auto object = entry.toObject();
      const QString provider_id = clean(object.value(QStringLiteral("id")).toString(), 128);
      const QString family = clean(object.value(QStringLiteral("family")).toString());
      auto family_weights = weights(object.value(QStringLiteral("weights")));
      auto family_styles = styles(object.value(QStringLiteral("styles")));
      auto subsets = strings(object.value(QStringLiteral("subsets")));
      if (provider_id.isEmpty() || family.isEmpty() || family_weights.empty() ||
          family_styles.empty() || subsets.empty()) continue;
      const auto license = fontsource_license(object.value(QStringLiteral("license")).toString(),
                                               family, object.value(QStringLiteral("type")).toString());
      FontFamilySummary summary;
      summary.id = opaque_id(QStringLiteral("family"),
          (output.revision + QChar(0x1f) + QStringLiteral("fontsource") + QChar(0x1f) + provider_id).toUtf8()).toStdString();
      summary.provider = FontProvider::fontsource;
      summary.provider_id = "fontsource";
      summary.provider_label = "Fontsource";
      summary.family = family.toStdString();
      summary.category = clean(object.value(QStringLiteral("category")).toString()).toStdString();
      summary.subsets = std::move(subsets); summary.weights = std::move(family_weights);
      summary.styles = std::move(family_styles);
      summary.variable = object.value(QStringLiteral("variable")).toBool();
      summary.license = license;
      corroborated[family.toCaseFolded().toStdString()] = license;
      next.families.push_back({std::move(summary), Impl::Source::fontsource, provider_id, {}, {}});
    }
  } else {
    output.warnings.push_back(QStringLiteral("Fontsource · provider-unavailable · %1").arg(error));
  }

  const auto key_status = google_key_status();
  QString google_key;
  if (key_status.source == GoogleKeyStatus::Source::environment)
    google_key = qEnvironmentVariable("VECTO_GOOGLE_FONTS_API_KEY");
  else if (key_status.source == GoogleKeyStatus::Source::encrypted_store) {
    google_key = font_manager_internal::stored_google_key();
  }
  if (google_key.isEmpty()) {
    output.warnings.push_back(QStringLiteral(
        "Google Fonts · missing-api-key · Configure an API key to include Google Fonts."));
  } else if (!canceled.load()) {
    QUrl url(QStringLiteral("https://www.googleapis.com/webfonts/v1/webfonts"));
    QUrlQuery query; query.addQueryItem(QStringLiteral("key"), google_key); url.setQuery(query);
    const QString partition = QString::fromLatin1(QCryptographicHash::hash(
        google_key.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
    QString google_error;
    const QByteArray bytes = impl_->json(QStringLiteral("google-") + partition,
        url.toString(QUrl::FullyEncoded), kCatalogBytes, force_refresh, canceled, &google_error);
    if (bytes.isEmpty()) {
      output.warnings.push_back(QStringLiteral("Google Fonts · provider-unavailable · %1").arg(google_error));
    } else {
      QUrl variable_url(url); QUrlQuery variable_query(variable_url);
      variable_query.addQueryItem(QStringLiteral("capability"), QStringLiteral("VF"));
      variable_url.setQuery(variable_query);
      QString variable_error;
      const QByteArray variable_bytes = impl_->json(
          QStringLiteral("google-variable-") + partition,
          variable_url.toString(QUrl::FullyEncoded), kCatalogBytes,
          force_refresh, canceled, &variable_error);
      QHash<QString, QJsonObject> variable_families;
      for (const auto entry : QJsonDocument::fromJson(variable_bytes).object()
               .value(QStringLiteral("items")).toArray()) {
        const auto object = entry.toObject();
        const QString name = clean(object.value(QStringLiteral("family")).toString());
        if (!name.isEmpty()) variable_families.insert(name.toCaseFolded(), object);
      }
      const auto items = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("items")).toArray();
      for (const auto entry : items) {
        if (next.families.size() >= application::kMaximumFontManagerFamilies) break;
        const auto object = entry.toObject();
        const QString family = clean(object.value(QStringLiteral("family")).toString());
        auto subsets = strings(object.value(QStringLiteral("subsets")));
        if (family.isEmpty() || subsets.empty()) continue;
        std::vector<Impl::AssetPrivate> assets;
        std::vector<std::uint16_t> family_weights;
        std::vector<FontStyle> family_styles;
        std::vector<FontAxis> axes;
        const auto variable = variable_families.value(family.toCaseFolded());
        for (const auto axis_value : variable.value(QStringLiteral("axes")).toArray()) {
          const auto axis = axis_value.toObject();
          const QString tag = clean(axis.value(QStringLiteral("tag")).toString(), 4);
          const double minimum = axis.value(QStringLiteral("start")).toDouble();
          const double maximum = axis.value(QStringLiteral("end")).toDouble();
          const double preferred = tag == QStringLiteral("wght") ? 400.0 :
              tag == QStringLiteral("wdth") ? 100.0 : 0.0;
          FontAxis parsed{tag.toStdString(), tag.toStdString(), minimum,
              std::clamp(preferred, minimum, maximum), maximum};
          if (application::valid_font_axis(parsed)) axes.push_back(std::move(parsed));
          if (axes.size() >= application::kMaximumFontManagerAxes) break;
        }
        const auto variants = object.value(QStringLiteral("variants")).toArray();
        const auto files = object.value(QStringLiteral("files")).toObject();
        const auto variable_files = variable.value(QStringLiteral("files")).toObject();
        for (const auto variant_value : variants) {
          const QString variant = variant_value.toString();
          const bool italic = variant.endsWith(QStringLiteral("italic"));
          QString numeric = variant; numeric.remove(QStringLiteral("italic"));
          const int weight = numeric == QStringLiteral("regular") || numeric.isEmpty() ? 400 : numeric.toInt();
          const bool variable_asset = variable_files.value(variant).isString();
          const QString locator = (variable_asset ? variable_files.value(variant) :
              files.value(variant)).toString().replace(
                  QStringLiteral("http://fonts.gstatic.com"),
                  QStringLiteral("https://fonts.gstatic.com"));
          if (weight < 1 || weight > 1000 ||
              !font_manager_internal::allowed_font_manager_url(locator, true)) continue;
          const auto style = italic ? FontStyle::italic : FontStyle::normal;
          if (std::ranges::find(family_weights, weight) == family_weights.end()) family_weights.push_back(weight);
          if (std::ranges::find(family_styles, style) == family_styles.end()) family_styles.push_back(style);
          assets.push_back({{}, Impl::Source::google, locator, family,
                            style_name(style), false});
          auto& value = assets.back().value;
          value.subset = QString::fromStdString(std::ranges::find(subsets, std::string("latin")) != subsets.end() ? "latin" : subsets.front());
          value.weight = weight; value.style = style; value.format = QStringLiteral("ttf");
          if (variable_asset) value.axes = axes;
          value.previewable = true;
        }
        if (assets.empty()) continue;
        std::ranges::sort(family_weights); const auto found = corroborated.find(family.toCaseFolded().toStdString());
        FontLicense license = found == corroborated.end() ? FontLicense{
            "License metadata unavailable", "", (family + QStringLiteral(". License metadata could not be verified; preview only.")).toStdString(), false}
            : found->second;
        FontFamilySummary summary;
        summary.id = opaque_id(QStringLiteral("family"),
            (output.revision + QChar(0x1f) + QStringLiteral("google") + QChar(0x1f) + family).toUtf8()).toStdString();
        summary.provider = FontProvider::google_fonts; summary.provider_id = "google-fonts";
        summary.provider_label = "Google Fonts"; summary.family = family.toStdString();
        summary.category = clean(object.value(QStringLiteral("category")).toString()).toStdString();
        summary.subsets = std::move(subsets); summary.weights = std::move(family_weights);
        summary.styles = std::move(family_styles); summary.variable = !axes.empty(); summary.license = license;
        for (std::size_t index = 0; index < assets.size(); ++index) {
          assets[index].license_verified = license.verified;
          assets[index].value.family_id = QString::fromStdString(summary.id);
          assets[index].value.id = opaque_id(QStringLiteral("asset"),
              (output.revision + family + assets[index].locator).toUtf8());
          assets[index].value.installable = license.verified;
        }
        next.families.push_back({std::move(summary), Impl::Source::google,
                                 slug(family), {}, std::move(assets)});
      }
    }
  }

  for (const auto& provider : read_providers()) {
    if (canceled.load() || next.families.size() >= application::kMaximumFontManagerFamilies) break;
    std::unordered_map<std::string, std::size_t> local_families;
    std::error_code ec; std::filesystem::recursive_directory_iterator iterator(
        QFileInfo(provider.root).filesystemFilePath(), std::filesystem::directory_options::skip_permission_denied, ec), end;
    std::size_t entries = 0, candidates = 0; std::uint64_t local_bytes = 0;
    for (; iterator != end && entries++ < 4096 && candidates < 256; iterator.increment(ec)) {
      if (ec) { ec.clear(); continue; }
      if (iterator.depth() >= 8) iterator.disable_recursion_pending();
      if (iterator->is_symlink(ec) || !iterator->is_regular_file(ec)) continue;
      const QString path = QFileInfo(iterator->path()).filePath();
      const QString suffix = QFileInfo(path).suffix().toLower();
      if (suffix != QStringLiteral("ttf") && suffix != QStringLiteral("otf")) continue;
      ++candidates;
      if (QFileInfo(path).size() <= 0 || QFileInfo(path).size() >
          static_cast<qint64>(application::kMaximumFontManagerFontBytes)) continue;
      local_bytes += static_cast<std::uint64_t>(QFileInfo(path).size());
      if (local_bytes > 128ull * 1024ull * 1024ull) break;
      QRawFont raw(path, 16.0);
      if (!raw.isValid() || clean(raw.familyName()).isEmpty()) continue;
      const QString family = clean(raw.familyName());
      const QString style = clean(raw.styleName()).isEmpty() ? QStringLiteral("Regular") : clean(raw.styleName());
      const auto style_kind = raw.style() == QFont::StyleItalic || raw.style() == QFont::StyleOblique
          ? FontStyle::italic : FontStyle::normal;
      const int weight = std::clamp(static_cast<int>(raw.weight()), 1, 1000);
      const std::string map_key = family.toCaseFolded().toStdString();
      std::size_t family_index{};
      if (const auto found = local_families.find(map_key); found != local_families.end()) family_index = found->second;
      else {
        FontFamilySummary summary;
        summary.id = opaque_id(QStringLiteral("family"),
            (output.revision + provider.id + family).toUtf8()).toStdString();
        summary.provider = FontProvider::local_folder; summary.provider_id = provider.id.toStdString();
        summary.provider_label = provider.label.toStdString(); summary.family = family.toStdString();
        summary.category = "Local folder"; summary.subsets = {"all"};
        summary.license = {"License metadata not supplied", "",
            QStringLiteral("Local folder \"%1\". You are responsible for permission to preview and install these font files.")
                .arg(provider.label).toStdString(), false};
        family_index = next.families.size(); local_families[map_key] = family_index;
        next.families.push_back({std::move(summary), Impl::Source::local,
                                 provider.id, provider.root, {}});
      }
      auto& target = next.families[family_index];
      if (target.assets.size() >= application::kMaximumFontManagerAssets) continue;
      if (std::ranges::find(target.value.weights, weight) == target.value.weights.end()) target.value.weights.push_back(weight);
      if (std::ranges::find(target.value.styles, style_kind) == target.value.styles.end()) target.value.styles.push_back(style_kind);
      target.value.variable = target.value.variable || !raw.fontTable(QByteArrayLiteral("fvar")).isEmpty();
      Impl::AssetPrivate asset{{}, Impl::Source::local, path, family, style, false};
      asset.value.family_id = QString::fromStdString(target.value.id);
      asset.value.id = opaque_id(QStringLiteral("asset"), (output.revision + path).toUtf8());
      asset.value.subset = QStringLiteral("all"); asset.value.weight = weight;
      asset.value.style = style_kind; asset.value.format = suffix;
      asset.value.previewable = true; asset.value.installable = true;
      target.assets.push_back(std::move(asset));
    }
  }

  std::ranges::sort(next.families, [](const auto& left, const auto& right) {
    return std::tie(left.value.family, left.value.provider_label) <
           std::tie(right.value.family, right.value.provider_label);
  });
  for (std::size_t index = 0; index < next.families.size(); ++index) {
    next.family_by_id[next.families[index].value.id] = index;
    for (const auto& asset : next.families[index].assets)
      next.assets[asset.value.id.toStdString()] = asset;
    output.families.push_back(next.families[index].value);
  }
  if (canceled.load()) { output.error = QStringLiteral("Catalog loading was canceled."); return output; }
  {
    std::scoped_lock lock(impl_->mutex); impl_->catalog = std::move(next);
  }
  if (output.families.empty()) output.error = QStringLiteral("No usable font providers were available.");
  return output;
}

ManagedFontFamilyDetail FontManagerService::load_family(
    const QString& revision, const QString& family_id, const QString& subset,
    const std::atomic_bool& canceled) {
  ManagedFontFamilyDetail output; output.revision = revision;
  Impl::FamilyPrivate family;
  {
    std::scoped_lock lock(impl_->mutex);
    if (impl_->catalog.revision != revision) { output.error = QStringLiteral("The catalog changed. Select the family again."); return output; }
    const auto found = impl_->catalog.family_by_id.find(family_id.toStdString());
    if (found == impl_->catalog.family_by_id.end()) { output.error = QStringLiteral("The selected family is unavailable."); return output; }
    family = impl_->catalog.families[found->second];
  }
  output.family = family.value;
  if (!safe_subset(subset) || std::ranges::find(family.value.subsets, subset.toStdString()) == family.value.subsets.end()) {
    output.error = QStringLiteral("The selected subset is unavailable."); return output;
  }
  if (family.source == Impl::Source::fontsource && family.assets.empty()) {
    QString error;
    const QString base = QStringLiteral("https://api.fontsource.org/v1/");
    const auto detail_bytes = impl_->json(QStringLiteral("fontsource-detail-") + family.provider_key,
        base + QStringLiteral("fonts/") + family.provider_key, kDetailBytes, false, canceled, &error);
    const auto version_bytes = impl_->json(QStringLiteral("fontsource-version-") + family.provider_key,
        base + QStringLiteral("version/") + family.provider_key, 128 * 1024, false, canceled, &error);
    if (detail_bytes.isEmpty() || version_bytes.isEmpty()) { output.error = error; return output; }
    const auto detail = QJsonDocument::fromJson(detail_bytes).object();
    const auto version = QJsonDocument::fromJson(version_bytes).object();
    const QString latest = clean(version.value(QStringLiteral("latest")).toString(), 64);
    static const QRegularExpression exact(QStringLiteral("^[0-9]+\\.[0-9]+\\.[0-9]+(?:\\.[0-9]+)?$"));
    if (!exact.match(latest).hasMatch()) { output.error = QStringLiteral("Fontsource returned invalid version metadata."); return output; }
    const auto variants = detail.value(QStringLiteral("variants")).toObject();
    if (family.value.variable) {
      const QString latest_variable = clean(version.value(QStringLiteral("latestVariable")).toString(), 64);
      QString variable_error;
      const auto variable_bytes = impl_->json(
          QStringLiteral("fontsource-variable-") + family.provider_key,
          base + QStringLiteral("variable/") + family.provider_key, 128 * 1024,
          false, canceled, &variable_error);
      const auto variable = QJsonDocument::fromJson(variable_bytes).object();
      std::vector<FontAxis> axes;
      const auto axes_object = variable.value(QStringLiteral("axes")).toObject();
      for (auto entry = axes_object.begin(); entry != axes_object.end(); ++entry) {
        const auto axis = entry.value().toObject(); bool min_ok{}, default_ok{}, max_ok{};
        const double minimum = axis.value(QStringLiteral("min")).toString().toDouble(&min_ok);
        const double default_value = axis.value(QStringLiteral("default")).toString().toDouble(&default_ok);
        const double maximum = axis.value(QStringLiteral("max")).toString().toDouble(&max_ok);
        FontAxis value{entry.key().toStdString(), entry.key().toStdString(), minimum,
                       default_value, maximum};
        if (min_ok && default_ok && max_ok && application::valid_font_axis(value)) axes.push_back(value);
        if (axes.size() >= application::kMaximumFontManagerAxes) break;
      }
      if (exact.match(latest_variable).hasMatch() && !axes.empty()) {
        QString preset = axes.size() == 1 && axes.front().tag == "wght" ?
            QStringLiteral("wght") : QStringLiteral("standard");
        for (const auto& axis : axes) if (axis.tag != "opsz" && axis.tag != "slnt" &&
            axis.tag != "wdth" && axis.tag != "wght") preset = QStringLiteral("full");
        const auto weight_axis = std::ranges::find(axes, std::string("wght"), &FontAxis::tag);
        const int weight = static_cast<int>(std::round(weight_axis == axes.end() ?
            family.value.weights.front() : weight_axis->default_value));
        for (const auto style : family.value.styles) {
          const QString style_key = style == FontStyle::italic ? QStringLiteral("italic") : QStringLiteral("normal");
          const QString locator = QStringLiteral("https://cdn.jsdelivr.net/fontsource/fonts/%1:vf@%2/%3-%4-%5.woff2")
              .arg(family.provider_key, latest_variable, subset, preset, style_key);
          Impl::AssetPrivate asset{{}, Impl::Source::fontsource, locator,
              QString::fromStdString(family.value.family), style_name(style), false};
          asset.value = {opaque_id(QStringLiteral("asset"), (revision + locator).toUtf8()),
              family_id, subset, weight, style, QStringLiteral("woff2"), axes, true, false};
          family.assets.push_back(std::move(asset));
        }
      }
    }
    for (const auto weight : family.value.weights) for (const auto style : family.value.styles) {
      if (family.assets.size() >= application::kMaximumFontManagerAssets) break;
      const QString style_key = style == FontStyle::italic ? QStringLiteral("italic") : QStringLiteral("normal");
      const QJsonValue manifest = variants.value(QString::number(weight)).toObject()
          .value(style_key).toObject().value(subset).toObject().value(QStringLiteral("url"))
          .toObject().value(QStringLiteral("ttf"));
      if (!manifest.isString()) continue;
      const QString locator = QStringLiteral("https://cdn.jsdelivr.net/fontsource/fonts/%1@%2/%3-%4-%5.ttf")
          .arg(family.provider_key, latest, subset, QString::number(weight), style_key);
      Impl::AssetPrivate asset{{}, Impl::Source::fontsource, locator,
          QString::fromStdString(family.value.family), style_name(style), family.value.license.verified};
      asset.value.family_id = family_id;
      asset.value.id = opaque_id(QStringLiteral("asset"), (revision + locator).toUtf8());
      asset.value.subset = subset; asset.value.weight = weight; asset.value.style = style;
      asset.value.format = QStringLiteral("ttf"); asset.value.previewable = true;
      asset.value.installable = family.value.license.verified;
      family.assets.push_back(std::move(asset));
    }
    {
      std::scoped_lock lock(impl_->mutex);
      if (impl_->catalog.revision != revision) { output.error = QStringLiteral("The catalog changed while loading the family."); return output; }
      const auto position = impl_->catalog.family_by_id.find(family_id.toStdString());
      if (position == impl_->catalog.family_by_id.end()) { output.error = QStringLiteral("The selected family is unavailable."); return output; }
      impl_->catalog.families[position->second].assets = family.assets;
      for (const auto& asset : family.assets) impl_->catalog.assets[asset.value.id.toStdString()] = asset;
    }
  }
  for (const auto& asset : family.assets) if (asset.value.subset == subset) output.assets.push_back(asset.value);
  if (output.assets.empty()) output.error = QStringLiteral("No usable TrueType assets were reported for this subset.");
  return output;
}

ManagedFontPreview FontManagerService::prepare_preview(
    const QString& revision, const QString& asset_id, const std::atomic_bool& canceled,
    FontTransferProgress progress) {
  ManagedFontPreview output;
  const auto asset = impl_->asset(revision, asset_id);
  if (!asset) { output.error = QStringLiteral("The catalog or selected asset is stale."); return output; }
  if (progress) progress(asset->source == Impl::Source::local ? QStringLiteral("read") : QStringLiteral("download"), 0, std::nullopt);
  QByteArray bytes;
  if (asset->source == Impl::Source::local) {
    QFile file(asset->locator);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() >
        static_cast<qint64>(application::kMaximumFontManagerFontBytes)) {
      output.error = QStringLiteral("The local font file could not be read safely."); return output;
    }
    bytes = file.read(application::kMaximumFontManagerFontBytes + 1);
  } else {
    const auto response = bounded_https_get(asset->locator,
        application::kMaximumFontManagerFontBytes, true, canceled, std::move(progress));
    if (!response.ok()) { output.error = response.error; return output; }
    bytes = response.bytes;
  }
  if (canceled.load()) { output.error = QStringLiteral("The transfer was canceled."); return output; }
  if (!supported_font_bytes(bytes, true)) {
    output.error = QStringLiteral("The selected asset is not a valid supported font."); return output;
  }
  output.content_id = opaque_id(QStringLiteral("font"),
      QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
  output.bytes = std::move(bytes); output.family = asset->family;
  output.style = asset->style_name; output.weight = asset->value.weight;
  output.axes = asset->value.axes;
  return output;
}

FontInstallResult FontManagerService::install_face(
    const QString& revision, const QString& asset_id, bool local_license_acknowledged,
    const std::atomic_bool& canceled, FontTransferProgress progress) {
  FontInstallResult output; output.face_count = 1;
  const auto asset = impl_->asset(revision, asset_id);
  if (!asset) { output.error = QStringLiteral("The catalog or selected asset is stale."); return output; }
  if (!asset->value.installable ||
      (asset->source == Impl::Source::local ? !local_license_acknowledged : !asset->license_verified)) {
    output.error = QStringLiteral("Installation requires verified provider license metadata or explicit local permission.");
    return output;
  }
  auto preview = prepare_preview(revision, asset_id, canceled, progress);
  QString format;
  if (!preview.ok()) { output.error = preview.error; return output; }
  if (!supported_font_bytes(preview.bytes, false, &format)) {
    output.error = QStringLiteral("Only validated standalone TTF or OTF faces can be installed."); return output;
  }
  if (progress) progress(QStringLiteral("validate"), preview.bytes.size(), preview.bytes.size());
  const QByteArray hash = QCryptographicHash::hash(preview.bytes, QCryptographicHash::Sha256).toHex();
  output.installed_face_id = opaque_id(QStringLiteral("font"), hash);
  QSettings settings;
  settings.beginGroup(QStringLiteral("fontManager/ownership"));
  if (settings.contains(output.installed_face_id)) {
    settings.endGroup(); output.already_installed_count = 1; return output;
  }
  const QString fonts_root = font_manager_internal::user_fonts_directory();
  if (!QDir().mkpath(fonts_root)) { settings.endGroup(); output.error = QStringLiteral("The current-user font directory is unavailable."); return output; }
  const QString destination = fonts_root + QStringLiteral("/Vecto-") +
      QString::fromLatin1(hash) + u'.' + format;
  QSaveFile file(destination);
  if (!file.open(QIODevice::WriteOnly) || file.write(preview.bytes) != preview.bytes.size() || !file.commit()) {
    settings.endGroup(); output.error = QStringLiteral("The font could not be staged in the current-user font directory."); return output;
  }
  if (progress) progress(QStringLiteral("install"), preview.bytes.size(), preview.bytes.size());
  QString value_name;
  if (!font_manager_internal::register_user_font(destination, preview.family,
      preview.style, format, &value_name, &output.error)) {
    QFile::remove(destination); settings.endGroup(); return output;
  }
  settings.setValue(output.installed_face_id, QStringList{destination, value_name,
      preview.family, preview.style, QString::fromLatin1(hash)});
  settings.endGroup(); settings.sync();
  font_manager_internal::notify_fonts_changed();
  output.installed_count = 1;
  return output;
}

FontInstallResult FontManagerService::install_family(
    const QString& revision, const QString& family_id, const QString& subset,
    bool local_license_acknowledged, const std::atomic_bool& canceled,
    FontTransferProgress progress) {
  auto detail = load_family(revision, family_id, subset, canceled);
  FontInstallResult output;
  if (!detail.ok()) { output.error = detail.error; return output; }
  std::vector<ManagedFontAsset> assets;
  for (const auto& asset : detail.assets) if (asset.installable) assets.push_back(asset);
  if (assets.size() > application::kMaximumFontManagerFamilyInstallFaces)
    assets.resize(application::kMaximumFontManagerFamilyInstallFaces);
  output.face_count = static_cast<int>(assets.size());
  for (const auto& asset : assets) {
    if (canceled.load()) { output.error = QStringLiteral("The family installation was canceled."); output.partial = output.installed_count > 0; return output; }
    auto one = install_face(revision, asset.id, local_license_acknowledged, canceled, progress);
    if (!one.ok()) { output.error = one.error; output.partial = output.installed_count + output.already_installed_count > 0; return output; }
    output.installed_count += one.installed_count;
    output.already_installed_count += one.already_installed_count;
    if (output.installed_face_id.isEmpty()) output.installed_face_id = one.installed_face_id;
  }
  return output;
}

std::vector<LocalFontProviderInfo> FontManagerService::local_providers() const {
  std::vector<LocalFontProviderInfo> output;
  for (const auto& value : read_providers()) output.push_back({value.id, value.label});
  return output;
}

bool FontManagerService::add_local_provider(const QString& path, const QString& label, QString* error) {
  auto providers = read_providers(); const QFileInfo info(path);
  if (!info.isDir()) { *error = QStringLiteral("Choose an existing folder."); return false; }
  const QString canonical = info.canonicalFilePath();
  if (providers.size() >= application::kMaximumFontManagerLocalProviders) { *error = QStringLiteral("The 16-provider limit was reached."); return false; }
  if (std::ranges::any_of(providers, [&](const auto& item) { return QFileInfo(item.root).canonicalFilePath().compare(canonical, Qt::CaseInsensitive) == 0; })) {
    *error = QStringLiteral("That folder is already configured."); return false;
  }
  const QString clean_label = clean(label.isEmpty() ? info.fileName() : label, 128);
  if (clean_label.isEmpty()) { *error = QStringLiteral("Provider names must contain visible text."); return false; }
  providers.push_back({QStringLiteral("local-provider-") + QUuid::createUuid().toString(QUuid::Id128), clean_label, canonical});
  write_providers(providers); return true;
}

bool FontManagerService::rename_local_provider(const QString& id, const QString& label, QString* error) {
  auto providers = read_providers(); const QString clean_label = clean(label, 128);
  if (clean_label.isEmpty()) { *error = QStringLiteral("Provider names must contain visible text."); return false; }
  const auto found = std::ranges::find(providers, id, &ProviderRecord::id);
  if (found == providers.end()) { *error = QStringLiteral("The provider no longer exists."); return false; }
  found->label = clean_label; write_providers(providers); return true;
}

bool FontManagerService::remove_local_provider(const QString& id, QString* error) {
  auto providers = read_providers(); const auto old = providers.size();
  std::erase_if(providers, [&](const auto& item) { return item.id == id; });
  if (providers.size() == old) { *error = QStringLiteral("The provider no longer exists."); return false; }
  write_providers(providers); return true;
}

bool FontManagerService::reveal_local_asset(const QString& revision, const QString& asset_id,
                                            QString* error) const {
  const auto asset = impl_->asset(revision, asset_id);
  if (!asset || asset->source != Impl::Source::local) { *error = QStringLiteral("The selected local asset is unavailable."); return false; }
  return font_manager_internal::reveal_font_file(asset->locator, error);
}

std::vector<InstalledFontInfo> FontManagerService::installed_fonts() const {
  std::vector<InstalledFontInfo> output;
  QSettings settings; settings.beginGroup(QStringLiteral("fontManager/ownership"));
  std::unordered_map<std::string, QStringList> owned;
  for (const auto& id : settings.childKeys()) owned[id.toStdString()] = settings.value(id).toStringList();
  settings.endGroup();
  for (const auto& family : QFontDatabase::families()) for (const auto& style : QFontDatabase::styles(family)) {
    const QFont font = QFontDatabase::font(family, style, 12);
    const QString id = opaque_id(QStringLiteral("font"), font_key(family, style, font.weight()).toUtf8());
    output.push_back({id, family, style, family + u' ' + style,
                      QStringLiteral("System or external user font"),
                      QStringLiteral("Standalone or collection"), false, false,
                      QStringLiteral("Only standalone current-user fonts installed and still owned by Vecto can be removed.")});
  }
  for (const auto& [id, values] : owned) if (values.size() >= 4) {
    output.push_back({QString::fromStdString(id), values[2], values[3], values[2] + u' ' + values[3],
                      QStringLiteral("Current user"), QStringLiteral("Standalone"), true, true, {}});
  }
  std::ranges::sort(output, [](const auto& left, const auto& right) {
    return std::tie(left.family, left.style, left.id) < std::tie(right.family, right.style, right.id);
  });
  return output;
}

bool FontManagerService::uninstall_font(const QString& installed_face_id, QString* error) {
  QSettings settings; settings.beginGroup(QStringLiteral("fontManager/ownership"));
  const QStringList values = settings.value(installed_face_id).toStringList();
  if (values.size() < 5) { settings.endGroup(); *error = QStringLiteral("This font is not removable because Vecto cannot prove ownership."); return false; }
  const QString path = values[0], value_name = values[1];
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || QString::fromLatin1(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex()) != values[4]) {
    settings.endGroup(); *error = QStringLiteral("The installed font changed; uninstall was blocked."); return false;
  }
  file.close();
  if (!font_manager_internal::remove_user_font(path, value_name, error)) {
    settings.endGroup(); return false;
  }
  settings.remove(installed_face_id); settings.endGroup(); settings.sync();
  font_manager_internal::notify_fonts_changed();
  return true;
}

}  // namespace vecto::ui::windows
