#pragma once

#include <QtCore/QSettings>

namespace vecto::ui::windows {

// Vecto's per-user preferences. The (organization, application) QSettings constructor
// always picks NativeFormat, which is the registry on Windows; this follows
// QSettings::defaultFormat() instead. The Windows desktop selects IniFormat at startup
// (%APPDATA%\Vecto\Vecto.ini), and test processes redirect IniFormat to their own folder.
inline QSettings application_settings() {
  return QSettings(QSettings::defaultFormat(), QSettings::UserScope,
                   QStringLiteral("Vecto"), QStringLiteral("Vecto"));
}

}  // namespace vecto::ui::windows
