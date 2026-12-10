#include "vecto/core/sound_signal_sampling.hpp"
#include "sound_effector_sampling.hpp"

namespace vecto::core {
SoundChannelInfluences sample_sound_signal(const SoundObjectIntent& effector,
    std::shared_ptr<const SoundAudioData> data, double seconds, std::uint32_t member, std::size_t members, bool scalar) {
  if (!effector.enabled || !std::isfinite(seconds)) return {};
  if (scalar) { member = 0; members = 1; }
  members = std::max<std::size_t>(1, members);
  member = static_cast<std::uint32_t>(std::min<std::size_t>(member, members - 1));
  std::optional<std::string> warning;
  const SoundAudioResolver resolver = [data = std::move(data)](const auto&) { return data; };
  const auto prepared = prepare_sound_audio_influence(effector, resolver, seconds, members, warning, scalar);
  return sound_channel_influences(effector, prepared, seconds, member, members, scalar);
}
} // namespace vecto::core
