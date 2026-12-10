#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; struct CreateRequest; struct HierarchyReceipt; }
namespace vecto_desktop::automation {
// API-006: the creation catalog (read), creation (`create`, API-008's `generator_create` and
// API-010's `field_create`)
// and hierarchy moves (`hierarchy_move`) on the editor thread.
[[nodiscard]] QJsonObject creation_catalog();
[[nodiscard]] bool hierarchy_method(const QString& method);
[[nodiscard]] QJsonObject hierarchy_mutation(const QString& method, const QJsonObject& params,
                                             vecto::core::EditorServices&);
// Shared with API-018 placement: the insertion context (`mode`, `references`, `primary`, `animation`;
// default mode `fallback`) and the creation receipt.
[[nodiscard]] vecto::core::CreateRequest creation_context(const QJsonObject& params, int fallback);
[[nodiscard]] QJsonObject hierarchy_receipt(const vecto::core::HierarchyReceipt&, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
