#pragma once
#include <QtCore/QJsonObject>
class QDir;
namespace vecto_desktop {
class VectoWindow;
class AutomationControlsSmoke final {
 public:
  static QJsonObject material_artwork(VectoWindow& window, const QDir& directory);
  static QJsonObject material_tags(VectoWindow& window, const QDir& directory);
  static QJsonObject run(VectoWindow& window, const QDir& directory);
};
}  // namespace vecto_desktop
