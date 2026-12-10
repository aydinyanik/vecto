#pragma once

#include "vecto/core/playback_cache_scene.hpp"

#include <cstdint>
#include <memory>

namespace vecto::core {

// A cached frame kept across unrendered edits (unrendered_objects.hpp) still carries the
// handles and artboard labels of the revision it was evaluated at. Returns a copy whose handles
// of canvas-placed Nulls and artboard labels match `authored`, with the handles placed by
// `sampled` (the frame's sampled document), or null when the scene is from that revision and
// `epoch` already or carries exactly those handles and labels (nothing to copy or store again).
// `exclude_guides` matches the evaluation that drops guides (Output).
[[nodiscard]] std::shared_ptr<PlaybackScene> refresh_playback_handles(const PlaybackScene& saved,
    const Document& authored, const Document& sampled, std::uint64_t epoch, bool exclude_guides);

}  // namespace vecto::core
