#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-023: the motion catalog and the motion profiles of explicit targets' keys (reads), and preset, curve preset,
// profile/handoff, dormant motion, position-offset and bake edits on explicit keys (`motion_edit`) on the editor
// thread.
[[nodiscard]] QJsonObject motion_catalog();
[[nodiscard]] QJsonObject describe_motion(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool motion_method(const QString& method);
[[nodiscard]] QJsonObject motion_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
