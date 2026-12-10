#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Retargeting R2: the document's Retarget Maps with their reports and, on request, Suggest Pairs with the installed
// synonym list (`retarget_map_describe`, nothing stored), and one Create, Set, Remove, Make Reverse or Mirror per
// `retarget_map_edit`.
[[nodiscard]] QJsonObject describe_retarget_maps(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool retarget_map_method(const QString& method);
[[nodiscard]] QJsonObject retarget_map_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
