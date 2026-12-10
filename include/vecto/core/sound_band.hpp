#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class SoundAudioResponse : std::uint8_t { rms, spectral_peak, transient, pitch, pitch_class, brightness, tonality, noise };
enum class SoundPitchClass : std::uint8_t { c, cs, d, ds, e, f, fs, g, gs, a, as, b };
enum class SoundAudioChannel : std::uint8_t { combined, left, right, difference };
enum class SoundBandDistribution : std::uint8_t { uniform, linear, logarithmic };
enum class SoundBandOutput : std::uint8_t { all, position, rotation, scale, color, opacity, value, source };

struct SoundBandIntent {
  bool enabled{true}, solo{}, normalize{}, invert{};
  SoundAudioResponse response{SoundAudioResponse::rms};
  SoundAudioChannel channel{SoundAudioChannel::combined};
  SoundBandDistribution distribution{SoundBandDistribution::logarithmic};
  SoundBandOutput output{SoundBandOutput::all};
  SoundPitchClass pitch_class{SoundPitchClass::c};
  double low_hz{20.0}, high_hz{20000.0};
  double gain{1.0}, floor{}, threshold{}, attack_seconds{}, release_seconds{}, overlap{}, falloff{};
  double pitch_confidence{.15}, output_low{}, output_high{1.0};
  friend bool operator==(const SoundBandIntent&, const SoundBandIntent&) = default;
};
inline constexpr std::array<std::string_view, 4> kSoundBandPrefixes{
    "effector.sound.audio.", "effector.sound.band2.", "effector.sound.band3.", "effector.sound.band4."};
inline constexpr std::array<std::string_view, 9> kSoundBandChoices{
    "enabled", "solo", "response", "channel", "distribution", "output", "pitch_class", "normalize", "invert"};
struct SoundBandNumber final {
  std::string_view suffix;
  const char* label;
  double SoundBandIntent::*member;
  double minimum, maximum;
};
inline constexpr std::array kSoundBandNumbers{
    SoundBandNumber{"low", "Band Low", &SoundBandIntent::low_hz, 0.0, 48000.0},
    SoundBandNumber{"high", "Band High", &SoundBandIntent::high_hz, 0.0, 48000.0},
    SoundBandNumber{"gain", "Gain", &SoundBandIntent::gain, 0.0, 1000.0},
    SoundBandNumber{"floor", "Floor", &SoundBandIntent::floor, 0.0, 1.0},
    SoundBandNumber{"threshold", "Threshold", &SoundBandIntent::threshold, 0.0, 1.0},
    SoundBandNumber{"attack", "Attack (s)", &SoundBandIntent::attack_seconds, 0.0, 2.0},
    SoundBandNumber{"release", "Release (s)", &SoundBandIntent::release_seconds, 0.0, 2.0},
    SoundBandNumber{"overlap", "Overlap", &SoundBandIntent::overlap, 0.0, 1.0},
    SoundBandNumber{"falloff", "Edge Falloff", &SoundBandIntent::falloff, 0.0, 0.5},
    SoundBandNumber{"pitch_confidence", "Pitch Confidence", &SoundBandIntent::pitch_confidence, 0.0, 1.0},
    SoundBandNumber{"output_low", "Output Low", &SoundBandIntent::output_low, 0.0, 1.0},
    SoundBandNumber{"output_high", "Output High", &SoundBandIntent::output_high, 0.0, 1.0}};

template<class Audio> decltype(auto) sound_audio_band(Audio& audio, std::size_t index) {
  // The primary band is the base subobject; all four slots have stable property addresses.
  if constexpr (std::is_const_v<Audio>)
    return index == 0 ? static_cast<const SoundBandIntent&>(audio) : audio.bands[index - 1];
  else return index == 0 ? static_cast<SoundBandIntent&>(audio) : audio.bands[index - 1];
}
template<class Band, class Visitor>
bool visit_sound_band(Band& band, std::string_view suffix, Visitor&& visit) {
  for (const auto& number : kSoundBandNumbers)
    if (suffix == number.suffix) return visit(band.*number.member);
  if (suffix == "enabled") return visit(band.enabled);
  if (suffix == "solo") return visit(band.solo);
  if (suffix == "normalize") return visit(band.normalize);
  if (suffix == "invert") return visit(band.invert);
  if (suffix == "pitch_class") return visit(band.pitch_class);
  if (suffix == "response") return visit(band.response);
  if (suffix == "channel") return visit(band.channel);
  if (suffix == "distribution") return visit(band.distribution);
  if (suffix == "output") return visit(band.output);
  return false;
}
inline bool valid_sound_band(const SoundBandIntent& band) noexcept {
  if (band.response > SoundAudioResponse::noise || band.pitch_class > SoundPitchClass::b || band.channel > SoundAudioChannel::difference ||
      band.distribution > SoundBandDistribution::logarithmic || band.output > SoundBandOutput::source) return false;
  for (const auto& number : kSoundBandNumbers) {
    const auto value = band.*number.member;
    if (!std::isfinite(value) || value < number.minimum || value > number.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
