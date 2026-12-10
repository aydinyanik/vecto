// GAME-041: the Game Preview's drift over the bridge. The export job's in-memory result is measured by
// the same native preview model the Export Game Character window's Game Preview tab draws
// (vecto/application/game_character_preview.hpp), so the numbers are the ones the tab shows.
#include "automation_game_preview.hpp"

#include "automation_protocol.hpp"
#include "vecto/application/game_character_export.hpp"
#include "vecto/application/game_character_preview.hpp"

#include <QtCore/QJsonArray>

#include <algorithm>  // GAME-042
#include <stdexcept>

namespace vecto_desktop::automation {

using namespace vecto;

namespace {

QJsonValue drift_json(const application::GameCharacterPreviewDrift& drift) {
  if (!drift.measured) return QJsonValue(QJsonValue::Null);
  return QJsonObject{{"drift", drift.drift}, {"frame", drift.frame}, {"part", text(drift.part)},
                     {"point", static_cast<double>(drift.vertex)}};
}

const char* mode_name(application::GameCharacterPreviewMode mode) {
  return mode == application::GameCharacterPreviewMode::corrections ? "corrections" : "live_mesh";
}

// GAME-042: the blend posed frame by frame by the same native model the tab draws.
QJsonValue blend_json(application::GameCharacterPreview& preview, const GamePreviewBlendRequest& request,
                      std::stop_token stop) {
  const auto& actions = preview.actions();
  const auto from = std::ranges::find(actions, request.from, &application::GameCharacterPreviewAction::name);
  const auto to = std::ranges::find(actions, request.to, &application::GameCharacterPreviewAction::name);
  if (from == actions.end() || to == actions.end() || from == to) return QJsonValue(QJsonValue::Null);
  const application::GameCharacterPreviewBlend blend{std::size_t(from - actions.begin()),
                                                     std::size_t(to - actions.begin()), request.mix};
  std::shared_ptr<const application::GameCharacterCrossfade> crossfade;
  if (request.snapshot)
    crossfade = application::build_game_character_crossfade(*request.snapshot, preview, blend, stop);
  if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
  preview.set_crossfade_reference(blend, crossfade);
  const auto span = preview.transition(blend);
  std::uint32_t first = 0;
  std::uint32_t last = span.frames;
  if (request.frame) {
    first = std::min(*request.frame, span.frames - 1);
    last = first + 1;
  }
  QJsonArray modes;
  for (const auto mode : preview.modes()) {
    QJsonArray frames;
    for (auto frame = first; frame < last; ++frame) {
      const auto picture = preview.blend_picture(mode, blend, frame);
      frames.append(QJsonObject{{"frame", static_cast<double>(frame)},
                                {"share", picture.blend_share},
                                {"crossfade", picture.crossfade},
                                {"drift", drift_json(picture.largest)}});
    }
    modes.append(QJsonObject{{"mode", mode_name(mode)}, {"frames", frames}});
  }
  QJsonObject compared{{"compared", crossfade && crossfade->reference != nullptr}};
  compared["failure"] = crossfade && !crossfade->failure.empty() ? QJsonValue(text(crossfade->failure))
                                                                 : QJsonValue(QJsonValue::Null);
  return QJsonObject{{"from", text(request.from)},
                     {"to", text(request.to)},
                     {"mix", request.mix},
                     {"frames", static_cast<double>(span.frames)},
                     {"frame_rate", span.frame_rate},
                     {"switch_frame", span.switch_frame},
                     {"crossfade_end", span.crossfade_end},
                     {"loop", span.loop},
                     {"crossfade", compared},
                     {"modes", modes}};
}

}  // namespace

QJsonValue game_character_preview_json(const application::GameCharacterExport& exported, std::stop_token stop,
                                       const GamePreviewBlendRequest* blend) {
  if (!exported.files || !exported.reference) return QJsonValue(QJsonValue::Null);
  std::shared_ptr<application::GameCharacterPreview> preview;
  try {
    preview = application::GameCharacterPreview::build(exported, nullptr, stop);
  } catch (const std::exception&) {
    if (stop.stop_requested()) throw;
    return QJsonValue(QJsonValue::Null);  // the files and the check line stay; only the preview is missing
  }
  QJsonArray modes;
  for (const auto mode : preview->modes()) {
    QJsonArray actions;
    for (std::size_t index = 0; index < preview->actions().size(); ++index) {
      const auto& action = preview->actions()[index];
      QJsonArray frames;
      for (const auto& frame : preview->frame_drift(mode, index)) frames.append(drift_json(frame));
      actions.append(QJsonObject{{"name", text(action.name)},
                                 {"frames", static_cast<double>(action.frames)},
                                 {"frame_rate", action.frame_rate},
                                 {"loop", action.loop},
                                 {"largest", drift_json(preview->action_drift(mode, index))},
                                 {"frame_drift", frames}});
    }
    modes.append(QJsonObject{
        {"mode", mode == application::GameCharacterPreviewMode::corrections ? "corrections" : "live_mesh"},
        {"actions", actions}});
  }
  QJsonObject result{{"tolerance", preview->tolerance()}, {"modes", modes}};
  if (blend) result["blend"] = blend_json(*preview, *blend, stop);  // GAME-042
  return result;
}

}  // namespace vecto_desktop::automation
