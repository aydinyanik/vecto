#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace vecto::core {

// The repeating profile of the Wave deformer (docs/features/deformers.md).
// Each cycle is one period of this profile; Amplitude, Frequency and Phase stay
// on the deformer itself.
enum class WaveWaveform : std::uint8_t { sine, triangle, square, sawtooth, scallop, loop };

// Where the profile sits relative to the source: across it, only on one side,
// or on one side that switches every cycle.
enum class WaveBias : std::uint8_t { centered, outward, inward, alternating };

inline constexpr std::array<std::pair<WaveWaveform, std::string_view>, 6> kWaveWaveformNames{{
    {WaveWaveform::sine, "sine"},
    {WaveWaveform::triangle, "triangle"},
    {WaveWaveform::square, "square"},
    {WaveWaveform::sawtooth, "sawtooth"},
    {WaveWaveform::scallop, "scallop"},
    {WaveWaveform::loop, "loop"}}};

inline constexpr std::array<std::pair<WaveBias, std::string_view>, 4> kWaveBiasNames{{
    {WaveBias::centered, "centered"},
    {WaveBias::outward, "outward"},
    {WaveBias::inward, "inward"},
    {WaveBias::alternating, "alternating"}}};

inline std::string_view wave_waveform_name(WaveWaveform value) noexcept {
  for (const auto& [waveform, name] : kWaveWaveformNames)
    if (waveform == value) return name;
  return "sine";
}

inline std::optional<WaveWaveform> parse_wave_waveform(std::string_view value) noexcept {
  for (const auto& [waveform, name] : kWaveWaveformNames)
    if (name == value) return waveform;
  return std::nullopt;
}

inline std::string_view wave_bias_name(WaveBias value) noexcept {
  for (const auto& [bias, name] : kWaveBiasNames)
    if (bias == value) return name;
  return "centered";
}

inline std::optional<WaveBias> parse_wave_bias(std::string_view value) noexcept {
  for (const auto& [bias, name] : kWaveBiasNames)
    if (name == value) return bias;
  return std::nullopt;
}

struct WaveShapeIntent final {
  WaveWaveform waveform{WaveWaveform::sine};
  // Percentages. Skew makes each cycle asymmetric; Roundness softens corners and jumps.
  double skew{};
  double roundness{};
  // Percentage. Scallop only: 0 keeps sine-shaped arcs, 100 makes them nearly circular.
  double fullness{};
  WaveBias bias{WaveBias::centered};
  // Along Curve: round each closed contour's cycle count so the wave meets itself
  // (to an even count when Bias is Alternating).
  bool whole_cycles{true};
  friend bool operator==(const WaveShapeIntent&, const WaveShapeIntent&) = default;
};

}  // namespace vecto::core
