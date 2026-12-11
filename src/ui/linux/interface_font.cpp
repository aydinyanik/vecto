#include "interface_font.hpp"

#include <QtGui/QFont>
#include <QtGui/QFontDatabase>

namespace vecto::ui::windows {

void install_interface_font() {
  const auto designed = QStringLiteral("Segoe UI");
  if (QFontDatabase::hasFamily(designed)) return;

  for (const auto* file : {"selawk.ttf", "selawksb.ttf", "selawkb.ttf"}) {
    const auto path = QStringLiteral(":/vecto/fonts/selawik/") + QLatin1String(file);
    if (QFontDatabase::addApplicationFont(path) < 0) qWarning("Interface font could not be loaded: %s", file);
  }
  QFont::insertSubstitution(designed, QStringLiteral("Selawik"));
}

}  // namespace vecto::ui::windows
