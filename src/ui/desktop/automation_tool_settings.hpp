#pragma once
#include <QtCore/QJsonObject>

class DesktopShell;
namespace vecto_desktop::automation {
// `tool_settings`: reads, and with a key present sets, the canvas tool options a script can
// change. `keep_children_in_place` (bool) is the Move/Rotate/Scale option beside the canvas
// mode switch (docs/workflows/c4d-hierarchy.md 3.1). Tool state: no document change, no undo.
[[nodiscard]] QJsonObject tool_settings(DesktopShell&, const QJsonObject& params);
}  // namespace vecto_desktop::automation
