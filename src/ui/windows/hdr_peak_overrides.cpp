#include "hdr_peak_overrides.hpp"

#include <QtCore/QSettings>
#include <QtCore/QVariantMap>
#include <QtGui/QScreen>

#include <cmath>

namespace vecto::ui::windows {
namespace {
const QString settings_key = QStringLiteral("display/hdrPeakOverrides");
}

QString hdr_monitor_identity(const QScreen& screen) {
  return QStringList{screen.manufacturer(), screen.model(), screen.serialNumber(), screen.name()}
      .join(QChar(u'\x1f'));
}

bool valid_hdr_peak(double nits) noexcept {
  return std::isfinite(nits) && nits > 0 && nits <= maximum_hdr_peak_nits;
}

std::optional<double> stored_hdr_peak_override(const QString& monitor) {
  const auto value = QSettings().value(settings_key).toMap().value(monitor);
  bool ok = false;
  const double nits = value.toDouble(&ok);
  if (!ok || !valid_hdr_peak(nits)) return std::nullopt;
  return nits;
}

void store_hdr_peak_override(const QString& monitor, std::optional<double> nits) {
  QSettings settings;
  auto overrides = settings.value(settings_key).toMap();
  if (nits) overrides.insert(monitor, *nits);
  else overrides.remove(monitor);
  if (overrides.isEmpty()) settings.remove(settings_key);
  else settings.setValue(settings_key, overrides);
}

}  // namespace vecto::ui::windows
