#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/sound_audio.hpp"

namespace vecto::core {
// Position XY, rotation, scale XY, legacy density, source, opacity, HSL, value.
// Indices follow the Effector output channels (see effector_transform_channels.inc).
using SoundChannelInfluences = std::array<double, 18>;
// The same signal used by generator members, before assignment strength and spatial Fields.
// Intent is sampled by the caller; this function has no playback history or side effects.
[[nodiscard]] SoundChannelInfluences sample_sound_signal(const SoundObjectIntent&,
    std::shared_ptr<const SoundAudioData>, double seconds, std::uint32_t member = 0, std::size_t members = 1,
    bool scalar = false);
} // namespace vecto::core
