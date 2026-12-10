#pragma once
#include "vecto/application/setup_interface.hpp"
#include <QtCore/QJsonObject>
namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
[[nodiscard]] vecto::application::SetupInterface custom_interface_request(const QJsonObject&, bool asset_interface);
[[nodiscard]] QJsonObject custom_interface_json(const vecto::application::SetupInterface&);
[[nodiscard]] QJsonObject describe_custom_interface(vecto::core::EditorServices&, const QJsonObject&);
[[nodiscard]] QJsonObject edit_custom_interface(vecto::core::EditorServices&, const QJsonObject&);
}
