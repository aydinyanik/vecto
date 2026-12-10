#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-013: the typography catalog, installed font faces and Text describe (reads) and text edits
// (`text_edit`) on the editor thread.
[[nodiscard]] QJsonObject text_catalog();
[[nodiscard]] QJsonObject text_fonts(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject describe_text(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool text_method(const QString& method);
[[nodiscard]] QJsonObject text_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
