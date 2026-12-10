#pragma once
#include <QtCore/QJsonObject>
namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
QJsonObject material_mutation(const QJsonObject&, vecto::core::EditorServices&);
QJsonObject describe_materials(vecto::core::EditorServices&, const QJsonObject&);
}
