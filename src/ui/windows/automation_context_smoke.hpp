#pragma once

#include <QtCore/QJsonArray>
#include <QtCore/QString>

class QDir;

namespace vecto_desktop {
class VectoWindow;

// Harness-only coordinator. Native UI actions bracket externally submitted IPC previews.
class AutomationContextSmoke final {
 public:
  void tick(VectoWindow& window, const QDir& directory);

 private:
  QString phase_;
  QJsonArray trace_;
};
}  // namespace vecto_desktop
