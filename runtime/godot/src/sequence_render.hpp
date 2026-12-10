// GAME-033: sequence attachments (drawing swaps) in the Godot binding. A sequence frame draws as
// a region quad from the runtime's pose, so the quad layout of character_mesh.hpp holds it; the
// layout only needs the atlas page its frames use.
//
// No Godot types here: plain data from the runtime core.
#pragma once

#include "vecto_runtime/character.hpp"

#include <cstdint>

namespace vecto_godot {

// The atlas page of a sequence attachment's frames: the page of its first frame that has a
// region, or kNone when no frame draws anything. Format 0.1 exporters write one atlas page, so
// every frame of a sequence lies on it.
std::uint32_t sequence_page(const vecto_runtime::Character& character, const vecto_runtime::AttachmentRecord& attachment);

}  // namespace vecto_godot
