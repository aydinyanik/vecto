#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-030 Audio FX (docs/slices/API-030-audio-fx.md): `audio_catalog` and `audio_describe` (reads) and `audio_edit`
// (one native Audio FX command on the editor thread).
[[nodiscard]] QJsonObject audio_catalog();
[[nodiscard]] QJsonObject describe_audio(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool audio_method(const QString& method);
[[nodiscard]] QJsonObject audio_mutation(const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
