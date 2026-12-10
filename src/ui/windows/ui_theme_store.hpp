#pragma once

#include "ui_theme_palette.hpp"
#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <optional>

namespace vecto::ui::windows {
struct CustomUiTheme {
  QString id;
  QString name;
  UiTheme base{};
  UiThemePalette palette;
  bool operator==(const CustomUiTheme&) const = default;
};

QByteArray encode_ui_theme(const CustomUiTheme& theme);
std::optional<CustomUiTheme> decode_ui_theme(const QByteArray& json, QString& error);
QList<CustomUiTheme> load_custom_ui_themes();
bool save_custom_ui_themes(const QList<CustomUiTheme>& themes);
const CustomUiTheme& active_custom_ui_theme();
bool set_custom_ui_theme(const CustomUiTheme& theme);

}  // namespace vecto::ui::windows
