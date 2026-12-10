#pragma once

// GAME-022: validation of chunk CTRL, path attachments, Path Follow entries and control and
// pose tracks (controls_validate.cpp).

#include "vecto_runtime/character.hpp"

namespace vecto_runtime {

// The rules of runtime/spec/format.md section "Controls, poses and paths"; false with `status` set.
bool validate_controls(const Character& character, LoadStatus& status);
// Whether a track with target kind "control" names a control and a value channel, or one
// with target kind "pose" names a pose and the weight channel.
bool valid_control_track(const Character& character, const TrackRecord& track) noexcept;

}  // namespace vecto_runtime
