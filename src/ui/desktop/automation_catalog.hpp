#pragma once
#include <QtCore/QJsonObject>

namespace vecto_desktop::automation {
// Python SDK-1: the read-only type catalog (`catalog`): per type token its family, label, create method and the
// inspector-applicable property addresses, plus one shared description per property address.
[[nodiscard]] QJsonObject type_catalog();
// API-010: the Field/Effector menu catalog (`field_catalog`); the type catalog seeds its Fields/Effectors from it.
// Both depend only on QtCore and vecto::application, so tools/sdk_catalog dumps the same catalog headlessly.
[[nodiscard]] QJsonObject field_catalog();
}  // namespace vecto_desktop::automation
