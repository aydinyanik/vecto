#pragma once
// GAME-007: the conformance harness on Vecto's side (docs/plans/game-character-runtime.md
// section 9). Vecto evaluates the captured document at rest and at every frame of every
// exported Action and records node world frames and cutout corners in character space
// (the reference); the runtime core poses the exported binary the same way and the
// runtime tool library compares the two (`vchar conform` runs the same comparison).
#include "vecto/application/game_character_export.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <cstdint>
#include <span>
#include <stop_token>
#include <string_view>

namespace vecto::application {

// Worker thread, after build_game_character_atlas: the reference of the plan's nodes and the
// atlas' slots (rest draw order). Evaluates the rest pose and each Action alone through the
// output evaluator. Throws std::runtime_error when an evaluation fails or is cancelled.
[[nodiscard]] vecto_runtime::tools::Reference game_character_reference(GameCharacterSnapshot&,
                                                                       const GameCharacterPlan&,
                                                                       const GameCharacterAtlas&,
                                                                       std::stop_token = {});

// GAME-030: Vecto's own crossfade of two Actions (by name) for the mixer's conformance.
// The rest copy plays `from` as a clip at frame 0 and `to` as a clip from `to_start` on,
// None on both sides, so the overlap crossfades them (animation_clip_mix). The reference
// holds the rest pose and one pose per whole frame of the overlap, each with the optional
// "mix" member (runtime/spec/format.md section 12). Throws std::runtime_error when an
// Action is missing, the clips cannot be placed or do not overlap, or an evaluation fails.
[[nodiscard]] vecto_runtime::tools::Reference game_character_crossfade_reference(
    GameCharacterSnapshot&, const GameCharacterPlan&, const GameCharacterAtlas&, std::string_view from,
    std::string_view to, double to_start, std::stop_token = {});

// GAME-042: Vecto's own crossfade of the Game Preview's blend, timed as the mixer's queue times
// it: `from` plays from frame 0 and `to` starts where `from` ends its first cycle (its duration),
// crossfading over `mix` seconds. The rest copy plays `from` as a clip covering
// [0, duration + mix) (Repeat when it loops) and `to` as a clip from `from`'s duration on, so their
// overlap crossfades them (animation_clip_mix). The reference holds the rest pose and one pose per
// whole frame of the crossfade (`from`'s frame unwrapped, with the "mix" member). The snapshot's
// `scene_sink` gets each crossfade frame's scene under `from`'s name. Throws std::runtime_error
// when the Actions' frame rates differ, a clip cannot be placed or timed, or an evaluation fails.
[[nodiscard]] vecto_runtime::tools::Reference game_character_queue_reference(
    GameCharacterSnapshot&, const GameCharacterPlan&, const GameCharacterAtlas&, std::string_view from,
    std::string_view to, double mix, std::stop_token = {});

// Loads the binary with the runtime core and compares its poses with the reference at the
// same-machine tolerance.
[[nodiscard]] GameCharacterConformance check_game_character(const vecto_runtime::tools::Reference&,
                                                            std::span<const std::uint8_t> binary);

}  // namespace vecto::application
