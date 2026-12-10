#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-016: the timeline state and the tracks of explicit targets (read), and transport, settings, key
// and track edits (`timeline_transport`, `timeline_settings`, `timeline_key_edit`, `timeline_track_edit`)
// on the editor thread.
[[nodiscard]] QJsonObject timeline_status(vecto::core::EditorServices&);
[[nodiscard]] QJsonObject describe_timeline(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool timeline_method(const QString& method);
[[nodiscard]] QJsonObject timeline_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
