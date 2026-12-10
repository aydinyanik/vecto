#pragma once
// Storyboard voice-over speech: Kokoro (82M, Apache-2.0) runs in vecto-depth-worker --kokoro, so
// the inference runtime never loads into Vecto. Text becomes phonemes here (voice_g2p.hpp).
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {
inline constexpr std::uint32_t kVoiceSampleRate = 24000;
// Fitting a line to a shot only speeds it up, never past this: faster sounds rushed. A line that
// is already short enough keeps its natural pace and the rest of the shot stays silent.
inline constexpr double kVoiceMaxSpeed = 1.3;
// The slowest a short line is drawn out to fill its shot; slower sounds unnatural.
inline constexpr double kVoiceMinSpeed = 0.85;
// A fitted line may end this much after the target and still fit (one video frame or less).
inline constexpr double kVoiceFitTolerance = .04;

// An installed Kokoro model: `folder` holds model.onnx, <voice>.bin files (published names,
// e.g. af_heart.bin) and us_gold.json, us_silver.json, gb_gold.json, gb_silver.json (misaki).
struct VoiceInstall final {
  std::filesystem::path runtime_library, plugin_library, folder;
};

struct VoiceLine final {
  std::vector<float> samples;  // mono, kVoiceSampleRate, silence trimmed at both ends
  double speed{1};             // Kokoro speed used
  double natural_seconds{};    // trimmed length at speed 1
  bool fits{true};             // false when even the fastest allowed speed is longer than the target
  std::vector<std::string> unknown_words;  // words spelled out because no dictionary had them
};

// English voice ids Kokoro ships (af_*, am_*, bf_*, bm_*), in display order; b* voices use the gb dictionaries.
[[nodiscard]] std::span<const std::string_view> kokoro_english_voices() noexcept;
[[nodiscard]] bool kokoro_voice_is_british(std::string_view voice) noexcept;

// One worker process for a batch of lines. Throws std::runtime_error with a message a user can read.
class VoiceSession final {
 public:
  explicit VoiceSession(const VoiceInstall&);
  ~VoiceSession();
  VoiceSession(const VoiceSession&) = delete;
  VoiceSession& operator=(const VoiceSession&) = delete;

  // target_seconds <= 0: natural speed. Otherwise the line is re-spoken faster or slower to fill the
  // target (Kokoro's own speed, never a time-stretch): measured at 1, then one correction pass, within
  // kVoiceMinSpeed..kVoiceMaxSpeed; fits=false when it is still too long at the fastest.
  VoiceLine speak(std::string_view text, std::string_view voice, double target_seconds, std::stop_token = {});

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// The speed that brings `natural_seconds` to `target_seconds`, within kVoiceMinSpeed..kVoiceMaxSpeed.
[[nodiscard]] double voice_fit_speed(double natural_seconds, double target_seconds) noexcept;
// Speech length is not exactly inverse to speed: corrects `speed` after measuring `measured_seconds`.
[[nodiscard]] double voice_corrected_speed(double speed, double measured_seconds, double target_seconds) noexcept;
// The samples between the first and last sound louder than about -50 dBFS.
[[nodiscard]] std::span<const float> voice_trim(std::span<const float> samples) noexcept;

// 24 kHz mono 16-bit PCM WAV, written atomically (temp + rename).
void write_voice_wav(const std::filesystem::path&, std::span<const float> samples);
}  // namespace vecto::application
