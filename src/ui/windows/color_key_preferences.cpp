#include "color_key_preferences.hpp"
#include "application_settings.hpp"

#include <QtCore/QSettings>

namespace vecto::ui::windows {
namespace {
constexpr auto preference_key = "interface/colorKeyDirection";
}  // namespace

ColorKeyDirection color_key_direction() {
  const auto saved = application_settings().value(QString::fromLatin1(preference_key)).toString();
  if (saved == QStringLiteral("horizontal")) return ColorKeyDirection::horizontal;
  if (saved == QStringLiteral("diagonal")) return ColorKeyDirection::diagonal;
  return ColorKeyDirection::vertical;
}

bool set_color_key_direction(ColorKeyDirection direction) {
  QString value;
  switch (direction) {
    case ColorKeyDirection::vertical: value = QStringLiteral("vertical"); break;
    case ColorKeyDirection::horizontal: value = QStringLiteral("horizontal"); break;
    case ColorKeyDirection::diagonal: value = QStringLiteral("diagonal"); break;
    default: return false;
  }
  auto settings = application_settings();
  settings.setValue(QString::fromLatin1(preference_key), value);
  settings.sync();
  return settings.status() == QSettings::NoError;
}

}  // namespace vecto::ui::windows
