#pragma once
#include "vecto/application/print_plan.hpp"
#include <QtCore/QJsonObject>

namespace vecto_desktop {
// Shared typed job parsing for the desktop, bridge and portable presets.
vecto::application::PrintSettings read_print_settings(const QJsonObject&);
QJsonObject portable_print_settings(const vecto::application::PrintSettings&);
QJsonObject validate_print_preset(const QJsonObject&);
}  // namespace vecto_desktop
