#pragma once
#include "vecto/core/animation_value.hpp"
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-014: the base appearance entries of explicit targets (read) and entry edits (`appearance_edit`)
// on the editor thread.
[[nodiscard]] QJsonObject describe_appearance(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool appearance_method(const QString& method);
[[nodiscard]] QJsonObject appearance_mutation(const QJsonObject& params, vecto::core::EditorServices&);
// An explicit protocol colour object (also used by API-015 FX colours); named inks refuse.
[[nodiscard]] vecto::core::Color protocol_color(const QJsonValue&);
}  // namespace vecto_desktop::automation
