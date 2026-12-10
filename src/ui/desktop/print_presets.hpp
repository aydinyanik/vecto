#pragma once
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>

namespace vecto_desktop {
QJsonArray print_presets();
QJsonObject find_print_preset(const QString& name);
// Explicit preference/file operations, never document edits or print submission.
QString edit_print_preset(const QString& operation, const QJsonObject& parameters);
}  // namespace vecto_desktop
