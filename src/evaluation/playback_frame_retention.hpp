#pragma once

#include "vecto/core/document.hpp"

namespace vecto::core {
// Each frame's pixels follow from the document sampled at that frame alone: its frames are
// independent (playback_independent_frames) and nothing reads other times, a history or a keyed
// speed integrated over earlier frames. A track edit then changes exactly the frames whose
// samples it changes, so the playback cache keeps the others (docs/features/playback-cache.md).
[[nodiscard]] bool playback_frame_local(const Document&);
}  // namespace vecto::core
