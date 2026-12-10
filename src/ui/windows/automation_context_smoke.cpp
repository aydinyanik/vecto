#include "automation_context_smoke.hpp"
#include "desktop_window.hpp"
#include "../desktop/automation_protocol.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/document_properties.hpp"

#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <stdexcept>

namespace vecto_desktop {
namespace {
void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
void record(const QDir& directory, const QString& name, const QJsonObject& value) {
  QSaveFile file(directory.filePath(name + ".json"));
  const auto data = QJsonDocument(value).toJson(QJsonDocument::Indented);
  require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit(),
          "Cannot write context evidence");
}
QJsonObject snapshot(VectoWindow& window) {
  auto& editor = window.editor();
  auto value = automation::document(editor);
  value["published_frame"] = editor.frame.scene().playback.frame;
  if (const auto owner = editor.session.selection().primary) {
    for (const auto property : {vecto::core::kTransformPositionX, vecto::core::kTransformPositionY}) {
      const auto sampled = vecto::core::animation_base_value(editor.session.displayed_document(), *owner, property);
      if (sampled && std::holds_alternative<double>(*sampled))
        value[QString::fromUtf8(property.data(), static_cast<qsizetype>(property.size()))] = std::get<double>(*sampled);
    }
  }
  value["audition"] = editor.motion.motion_audition_active();
  value["transaction"] = editor.session.transaction_active();
  value["undo_size"] = static_cast<double>(editor.session.undo_size());
  return value;
}
}  // namespace

void AutomationContextSmoke::tick(VectoWindow& window, const QDir& directory) {
  using namespace vecto::core;
  auto& editor = window.editor();
  const auto requested = [&](const QString& name) {
    return QFileInfo::exists(directory.filePath(name + ".request")) &&
        !QFileInfo::exists(directory.filePath(name + ".json"));
  };
  const auto finish = [&] {
    auto value = snapshot(window); value["trace"] = trace_;
    record(directory, phase_ + "-stopped", value);
    trace_ = {}; phase_.clear();
  };
  if (!phase_.isEmpty()) {
    require(trace_.size() < 12000, "Context trace exceeded its bounded lifetime");
    trace_.append(snapshot(window));
    if (requested(phase_ + "-stop")) {
      if (phase_ == "playing") require(editor.timeline.set_playing(false).ok, "Stop playback");
      if (phase_ == "audition") editor.motion.end_motion_audition();
      if (phase_ == "gesture") require(editor.session.cancel_transaction().ok, "Cancel held field edit");
      window.canvas().submit_scene(); window.sync_panels({});
      finish();
    }
    return;
  }
  for (const QString name : {QStringLiteral("paused"), QStringLiteral("playing"),
                            QStringLiteral("audition"), QStringLiteral("gesture")}) {
    if (!requested(name)) continue;
    require(!editor.timeline.playing() && !editor.session.transaction_active(), "Context setup is not idle");
    if (name == "paused" || name == "playing") {
      require(editor.timeline.set_current_frame(40).ok, "Set off-preview live frame");
      if (name == "playing") {
        require(editor.timeline.set_preview_range(40, 80).ok &&
                editor.timeline.set_preview_playback(true).ok &&
                editor.timeline.set_loop_playback(true).ok && editor.timeline.set_playing(true).ok,
                "Start bounded production playback");
      }
    } else if (name == "audition") {
      const auto& tracks = editor.session.document().base_animation_tracks();
      require(!tracks.empty() && tracks.front().keys.size() == 2, "Audition requires the API-created keys");
      require(editor.timeline.select_timeline_keys({{tracks.front().id, tracks.front().keys.front().id}}).ok,
              "Select native motion interval");
      require(editor.motion.begin_motion_audition(std::nullopt, MotionKeySide::outgoing).ok,
              "Start native motion audition");
    } else {
      require(editor.session.begin_transaction("API-001 held gesture").ok, "Begin held native gesture");
    }
    window.canvas().submit_scene(); window.sync_panels({});
    phase_ = name; trace_ = {};
    record(directory, name, snapshot(window));
    break;
  }
}
}  // namespace vecto_desktop
