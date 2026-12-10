#pragma once
// GAME-041: the Game Preview's drift over the bridge (automation_game_preview.cpp).
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>

#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace vecto::application {
struct GameCharacterExport;
struct GameCharacterSnapshot;  // GAME-042
}  // namespace vecto::application

namespace vecto_desktop::automation {

// GAME-042: `preview_blend={from, to, mix=0.2[, frame]}`: the Game Preview's blend of two Actions,
// with a copy of the job's snapshot for Vecto's own crossfade.
struct GamePreviewBlendRequest final {
  std::string from;
  std::string to;
  double mix{0.2};
  std::optional<std::uint32_t> frame;
  std::shared_ptr<vecto::application::GameCharacterSnapshot> snapshot;
};

// `export(kind="game_character", dry_run=true, check=true, preview=true[, fit=false])`: the drift the
// Game Preview shows, measured on the job's in-memory export: {tolerance, modes: [{mode "live_mesh" |
// "corrections", actions: [{name, frames, frame_rate, loop, largest: {drift, frame, part, point} | null,
// frame_drift: [{frame, drift, part, point} | null]}]}]}; drift in units (document pixels). Null
// when the export could not be checked against the runtime.
// GAME-042, with `blend`: also "blend": {from, to, mix, frames, frame_rate, switch_frame, crossfade_end,
// loop, crossfade: {compared, failure}, modes: [{mode, frames: [{frame, share, crossfade, drift: {drift,
// frame, part, point} | null}]}]}: each frame of the transition (or the requested one) posed by the
// runtime's mixer, its share of `to`, and its drift from Vecto (Vecto's crossfade inside the crossfade).
[[nodiscard]] QJsonValue game_character_preview_json(const vecto::application::GameCharacterExport& exported,
                                                     std::stop_token stop,
                                                     const GamePreviewBlendRequest* blend = nullptr);

}  // namespace vecto_desktop::automation
