#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-025 spatial (docs/slices/API-025-spatial.md): `scene_describe` (read), `scene_create` (cameras, area lights,
// shadow catchers and perspective objects through API-006's creation flow) and `scene_edit` (Make/Remove 3D, output
// camera, shadow catcher placement, environment image, Move in 3D) on the editor thread.
[[nodiscard]] QJsonObject describe_scene(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool scene_method(const QString& method);
[[nodiscard]] QJsonObject scene_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
