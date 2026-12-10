#pragma once
#include <QtCore/QJsonObject>
namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
[[nodiscard]] QJsonObject describe_preset_inputs(vecto::core::EditorServices&, const QJsonObject&);
[[nodiscard]] QJsonObject unpack_preset(vecto::core::EditorServices&, const QJsonObject&);
}
