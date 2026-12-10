#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; struct PropertyEditRequest; }
namespace vecto_desktop::automation {
// API-004: shared-catalog descriptions of explicit existing targets (side-effect free).
[[nodiscard]] QJsonObject describe_properties(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool property_method(const QString& method);
// SDK-2a: a creation's optional `values` (property_edit's edit objects) for create_with_values; false when absent.
[[nodiscard]] bool creation_values(const QJsonObject& params, vecto::core::PropertyEditRequest& request);
// Runs one property edit or arrangement on the editor thread; refusals carry per-target codes.
[[nodiscard]] QJsonObject property_mutation(const QString& method, const QJsonObject& params,
                                            vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
