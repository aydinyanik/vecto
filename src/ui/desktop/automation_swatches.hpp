#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-019: the document's swatches (`swatch_describe`, read) and swatch edits incl. ASE import/export
// (`swatch_edit`) on the editor thread (docs/slices/API-019-libraries.md).
[[nodiscard]] QJsonObject describe_swatches(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool swatch_method(const QString& method);
[[nodiscard]] QJsonObject swatch_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
