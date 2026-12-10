#pragma once
#include "audio_fx_processor.hpp"

namespace vecto::core {
// Signal-independent -90 dB history/lifetime bound, capped per recirculating stage.
[[nodiscard]] double audio_delay_tail(double seconds, double feedback, double high_cut) noexcept;
// Potential clip-presentation tail (before mute/visibility/loop clipping).
// Serial stage/chain budgets add. Dynamic stages use their declared maximum.
[[nodiscard]] double audio_fx_tail_seconds(std::span<const AudioFxControls>, double end_frame, std::uint32_t rate);
} // namespace vecto::core
