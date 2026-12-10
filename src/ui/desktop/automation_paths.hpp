#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-011: Curve describe and Shape Builder regions (reads) and path edits (`path_edit`) on the
// editor thread.
[[nodiscard]] QJsonObject describe_paths(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject path_regions(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool path_method(const QString& method);
[[nodiscard]] QJsonObject path_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
