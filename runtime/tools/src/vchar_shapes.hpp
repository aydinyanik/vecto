#pragma once

// GAME-034: `vchar shapes <file> <action> <frame> [<x> <y>]` (vchar_shapes.cpp).

#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime::tools {

// Poses the action (`-` for the setup pose) at `frame` and prints, one line each:
//   "point <name> <a> <b> <c> <d> <tx> <ty>"   every attach point's character-space frame
//   "clip <name> <slot> ..."                   every clip and the slots it clips
//   "bounds <name>"                            every bounds shape
// and, with a character-space point, "inside <name> <0|1>" for every bounds and clip shape and
// "hit <name>" (or "hit -") for hit_test_bounds. Returns the exit code.
int pose_shapes(const std::string& path, std::string_view action_name, std::string_view frame_text,
                const std::vector<std::string>& point);

}  // namespace vecto_runtime::tools
