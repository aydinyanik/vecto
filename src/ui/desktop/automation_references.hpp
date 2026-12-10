#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-007: reference description (read) and reference edits (`reference_edit`) on the editor thread.
[[nodiscard]] QJsonObject describe_references(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool reference_method(const QString& method);
[[nodiscard]] QJsonObject reference_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
