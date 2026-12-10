#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; struct StrokeEditRequest; }
namespace vecto_desktop::automation {
// API-012: the built-in brush catalog and stroke describe (reads) and stroke edits (`stroke_edit`) on
// the editor thread.
[[nodiscard]] QJsonObject stroke_catalog();
[[nodiscard]] QJsonObject describe_strokes(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool stroke_method(const QString& method);
[[nodiscard]] QJsonObject stroke_mutation(const QJsonObject& params, vecto::core::EditorServices&);
// A `stroke_edit` request's parameters (API-022 draws Pencil strokes into cels with them).
[[nodiscard]] vecto::core::StrokeEditRequest stroke_request(const QJsonObject& params);
}  // namespace vecto_desktop::automation
