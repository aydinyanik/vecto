#include "ui_theme_store.hpp"
#include "application_settings.hpp"
#include "ui_theme.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSettings>
#include <QtCore/QSet>

namespace vecto::ui::windows {

QByteArray encode_ui_theme(const CustomUiTheme& theme) {
  QJsonObject colors;
  for (std::size_t i = 0; i < theme_color_roles.size(); ++i)
    colors.insert(QLatin1String(theme_color_roles[i].id), theme.palette.colors[i].name());
  return QJsonDocument(QJsonObject{{"format", "vecto-theme"}, {"version", 1},
      {"id", theme.id}, {"name", theme.name}, {"base", static_cast<int>(theme.base)},
      {"borderless", theme.palette.borderless},
      {"rounding", theme.palette.rounding}, {"colors", colors}}).toJson();
}

std::optional<CustomUiTheme> decode_ui_theme(const QByteArray& json, QString& error) {
  error.clear();
  const auto fail = [&]() -> std::optional<CustomUiTheme> {
    error = QStringLiteral("Not a valid Vecto theme. Expected a name, a built-in base and all opaque #RRGGBB colors.");
    return std::nullopt;
  };
  if (json.size() > 65536) return fail();
  QJsonParseError parse;
  const auto document = QJsonDocument::fromJson(json, &parse);
  if (parse.error != QJsonParseError::NoError || !document.isObject()) return fail();
  const auto object = document.object();
  const auto base = object.value("base").toInt(-1);
  if (object.value("format") != QJsonValue("vecto-theme") || object.value("version") != QJsonValue(1) ||
      base < 0 || base >= static_cast<int>(ui_themes.size()) || !object.value("borderless").isBool()) return fail();
  CustomUiTheme theme;
  theme.id = object.value("id").toString();
  theme.name = object.value("name").toString().trimmed();
  if (theme.id.isEmpty() || theme.id.size() > 128 || theme.name.isEmpty() || theme.name.size() > 80) return fail();
  theme.base = static_cast<UiTheme>(base);
  theme.palette.base = theme.base;
  theme.palette.borderless = object.value("borderless").toBool();
  // Theme files without rounding keep the canonical radii.
  const auto rounding = object.value("rounding").toInt(100);
  if (rounding < min_rounding_percent || rounding > max_rounding_percent) return fail();
  theme.palette.rounding = rounding;
  const auto colors = object.value("colors").toObject();
  static const QRegularExpression hex(QStringLiteral("^#[0-9a-fA-F]{6}$"));
  for (std::size_t i = 0; i < theme_color_roles.size(); ++i) {
    // Gutters inherit the chosen base until the theme supplies an explicit color.
    if (i == static_cast<std::size_t>(ThemeColorRole::Gutter) && !colors.contains("gutter")) {
      theme.palette.colors[i] = QColor(workspace_gutter_color(theme.base).name());
      continue;
    }
    const auto value = colors.value(QLatin1String(theme_color_roles[i].id)).toString();
    if (!hex.match(value).hasMatch()) return fail();
    theme.palette.colors[i] = QColor(value);
  }
  return theme;
}

QList<CustomUiTheme> load_custom_ui_themes() {
  auto settings = application_settings();
  const auto array = QJsonDocument::fromJson(settings.value(QStringLiteral("interface/custom-themes")).toByteArray()).array();
  QList<CustomUiTheme> result;
  QSet<QString> ids;
  for (const auto& entry : array) {
    QString error;
    auto theme = decode_ui_theme(QJsonDocument(entry.toObject()).toJson(), error);
    if (theme && !ids.contains(theme->id)) { ids.insert(theme->id); result.append(*theme); }
  }
  return result;
}

bool save_custom_ui_themes(const QList<CustomUiTheme>& themes) {
  QJsonArray array;
  for (const auto& theme : themes) array.append(QJsonDocument::fromJson(encode_ui_theme(theme)).object());
  auto settings = application_settings();
  settings.setValue(QStringLiteral("interface/custom-themes"), QJsonDocument(array).toJson(QJsonDocument::Compact));
  settings.sync();
  return settings.status() == QSettings::NoError;
}
}  // namespace vecto::ui::windows
