#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-015: the FX catalog, Style tags and FX stacks of explicit targets (read) and Style tag / FX edits
// (`style_edit`, `effect_edit`) on the editor thread.
[[nodiscard]] QJsonObject effect_catalog(const QJsonObject& params);
[[nodiscard]] QJsonObject describe_styles(vecto::core::EditorServices&, const QJsonObject& params, bool effects);
[[nodiscard]] bool effect_method(const QString& method);
[[nodiscard]] QJsonObject effect_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
