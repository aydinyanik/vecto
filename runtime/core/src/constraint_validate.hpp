#pragma once

// GAME-020: validation of the constraint program (constraint_validate.cpp).

#include "vecto_runtime/character.hpp"

namespace vecto_runtime {

// The rules of runtime/spec/format.md section "Constraints"; false with `status` set.
bool validate_constraints(const Character& character, LoadStatus& status);
// Whether a track with target kind "constraint" names an entry and the strength channel.
bool valid_constraint_track(const Character& character, const TrackRecord& track) noexcept;

}  // namespace vecto_runtime