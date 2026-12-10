#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-009: the deformer describe (read) and deformer edits (`deformer_edit`) on the editor thread.
[[nodiscard]] QJsonObject describe_deformers(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool deformer_method(const QString& method);
[[nodiscard]] QJsonObject deformer_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
