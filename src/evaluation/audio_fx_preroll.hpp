#pragma once
#include "audio_fx_processor.hpp"
#include <functional>

namespace vecto::core {
// Callback samples the renderer's control lattice, returning false outside the
// clip. Warped composition clocks inspect every output sample (grid_frames=1).
using AudioFxHistorySample = std::function<bool(std::int64_t, std::span<AudioFxRamp>)>;
[[nodiscard]] double audio_fx_preroll(std::span<const AudioFxControls>, std::uint32_t rate,
    double available, std::int64_t last_block, const AudioFxHistorySample&, unsigned grid_frames = 32);
} // namespace vecto::core
