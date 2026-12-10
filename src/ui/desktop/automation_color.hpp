#pragma once
#include <QtCore/QJsonObject>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-040 document color management (docs/slices/API-040-color-management.md): `color_describe` (read) and
// `color_edit` (one ColorCommands command on the editor thread; ICC files are read as the desktop's choosers do).
[[nodiscard]] QJsonObject describe_color(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject color_edit(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
