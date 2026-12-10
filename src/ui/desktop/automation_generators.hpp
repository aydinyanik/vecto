#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-008: the generator catalog and describe (reads) and generator edits (`generator_edit`)
// on the editor thread; `generator_create` shares API-006's creation receipt.
[[nodiscard]] QJsonObject generator_catalog();
[[nodiscard]] QJsonObject describe_generators(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool generator_method(const QString& method);
[[nodiscard]] QJsonObject generator_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
