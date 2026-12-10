#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-029 3D GPU particles (docs/slices/API-029-particles.md): `particle_describe` (read), `particle_create` and
// `particle_edit` (one native step on the editor thread).
[[nodiscard]] QJsonObject describe_particles(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool particle_method(const QString& method);
[[nodiscard]] QJsonObject particle_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
