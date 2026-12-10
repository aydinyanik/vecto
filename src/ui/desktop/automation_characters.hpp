#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Retargeting R1: Character Definitions of explicit roots (`character_describe`), Suggest Chains with the installed
// synonym list (`character_suggest`, nothing stored) and one Define, Set or Remove per `character_edit`.
[[nodiscard]] QJsonObject describe_characters(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject suggest_characters(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool character_method(const QString& method);
[[nodiscard]] QJsonObject character_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
