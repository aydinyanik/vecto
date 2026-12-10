#pragma once

// GAME-012: `vchar pose <file> <action> <frame> --indices` (vchar_indices.cpp).

#include <string>
#include <string_view>

namespace vecto_runtime::tools {

// Prints every mesh draw's indices at `frame` of the action, one line per draw:
// "indices <slot> i0 i1 ...", relative to the draw's first vertex. Returns the exit code.
int pose_indices(const std::string& path, std::string_view action_name, std::string_view frame_text);

}  // namespace vecto_runtime::tools
