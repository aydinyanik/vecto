#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-005: object editing (`object_edit`) and artboards (`artboard_edit`) on the editor thread.
[[nodiscard]] bool object_method(const QString& method);
[[nodiscard]] QJsonObject object_mutation(const QString& method, const QJsonObject& params,
                                          vecto::core::EditorServices&);
// Stage 12b: `storyboard_describe` (read): a board's shots in play order with source, timing and notes.
[[nodiscard]] QJsonObject describe_storyboard(vecto::core::EditorServices&, const QJsonObject& params);
}  // namespace vecto_desktop::automation
