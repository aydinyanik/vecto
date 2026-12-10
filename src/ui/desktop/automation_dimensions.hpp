#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-043 (docs/slices/API-043-remaining-creation.md): `dimension_describe` (read: attachment points and Live
// Dimensions), `dimension_create` / `dimension_attach` (the Dimension tool and the inspector's Pick Start/End) and
// `selection_object_create` (Create Selection Object from explicit members) on the editor thread.
[[nodiscard]] QJsonObject describe_dimensions(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool dimension_method(const QString& method);
[[nodiscard]] QJsonObject dimension_mutation(const QString& method, const QJsonObject& params,
                                             vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
