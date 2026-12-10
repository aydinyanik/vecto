#pragma once
// HDR-001 per-monitor peak overrides, persisted in application settings (never
// document state). One monitor's override is never applied to another monitor.
#include <QtCore/QString>

#include <optional>

class QScreen;

namespace vecto::ui::windows {

// Largest accepted peak: the PQ encoding's 10,000 cd/m² ceiling.
inline constexpr double maximum_hdr_peak_nits = 10000;

// Manufacturer, model, serial number and connector. Two identical panels on
// different connectors stay distinct.
[[nodiscard]] QString hdr_monitor_identity(const QScreen& screen);
[[nodiscard]] bool valid_hdr_peak(double nits) noexcept;
// None when the monitor has no valid stored override.
[[nodiscard]] std::optional<double> stored_hdr_peak_override(const QString& monitor);
// None clears the monitor's override.
void store_hdr_peak_override(const QString& monitor, std::optional<double> nits);

}  // namespace vecto::ui::windows
