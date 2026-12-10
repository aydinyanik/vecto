#pragma once

// GAME-034: validation of chunks CLIP and PNTS (clip_validate.cpp).

#include "vecto_runtime/character.hpp"

namespace vecto_runtime {

// The rules of runtime/spec/format.md section 23; false with `status` set.
bool validate_clips(const Character& character, LoadStatus& status);

}  // namespace vecto_runtime
