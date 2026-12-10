#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// FXG-1: an FX Graph's nodes and image wiring (`fx_graph_describe`) and node / wiring edits
// (`fx_graph_edit`) on the editor thread. Member FX parameters use the ordinary FX methods.
[[nodiscard]] QJsonObject describe_fx_graph(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool fx_graph_method(const QString& method);
[[nodiscard]] QJsonObject fx_graph_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
