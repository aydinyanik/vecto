#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-022: Drawing Layer describe (read), Drawing Layer creation (`drawing_create`) and cel, timing and stroke edits
// at explicit frames (`drawing_edit`) on the editor thread.
[[nodiscard]] QJsonObject describe_drawings(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool drawing_method(const QString& method);
[[nodiscard]] QJsonObject drawing_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
