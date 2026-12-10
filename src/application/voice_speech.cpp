#include "voice_speech.hpp"
#include "depth_ai_process.hpp"
#include "depth_ai_protocol.hpp"
#include "voice_g2p.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace vecto::application {
namespace {
namespace fs = std::filesystem;

constexpr std::array<std::string_view, 28> kEnglishVoices{
    "af_heart", "af_bella", "af_nicole", "af_aoede", "af_kore", "af_sarah", "af_nova", "af_sky", "af_alloy",
    "af_jessica", "af_river", "am_michael", "am_fenrir", "am_puck", "am_echo", "am_eric", "am_liam", "am_onyx",
    "am_adam", "am_santa", "bf_emma", "bf_isabella", "bf_alice", "bf_lily", "bm_george", "bm_fable", "bm_lewis",
    "bm_daniel"};

// Each voice file: one 256-value style per phrase length 1..510.
constexpr std::size_t kStyleRows = 510;
constexpr std::uintmax_t kVoiceFileBytes = kStyleRows * kVoiceStyleSize * sizeof(float);
// Pause between pieces of a long line, before speed.
constexpr double kPieceGapSeconds = .2;
// Sound below this is silence for trimming (about -50 dBFS).
constexpr float kSilence = .003F;
// Kept around trimmed speech so consonants are not clipped.
constexpr std::size_t kTrimMargin = kVoiceSampleRate / 100;

double seconds_of(std::size_t samples) { return double(samples) / kVoiceSampleRate; }

bool safe_voice_name(std::string_view voice) {
  return !voice.empty() && voice.size() < 64 && std::ranges::all_of(voice, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}
}  // namespace

std::span<const std::string_view> kokoro_english_voices() noexcept { return kEnglishVoices; }

bool kokoro_voice_is_british(std::string_view voice) noexcept { return voice.starts_with('b'); }

double voice_fit_speed(double natural_seconds, double target_seconds) noexcept {
  if (!(target_seconds > 0) || !(natural_seconds > 0)) return 1;
  return std::clamp(natural_seconds / target_seconds, kVoiceMinSpeed, kVoiceMaxSpeed);
}

double voice_corrected_speed(double speed, double measured_seconds, double target_seconds) noexcept {
  if (!(target_seconds > 0) || !(measured_seconds > 0)) return speed;
  return std::clamp(speed * measured_seconds / target_seconds, kVoiceMinSpeed, kVoiceMaxSpeed);
}

std::span<const float> voice_trim(std::span<const float> samples) noexcept {
  const auto loud = [](float value) { return std::abs(value) > kSilence; };
  const auto first = std::ranges::find_if(samples, loud);
  if (first == samples.end()) return {};
  const auto last = std::find_if(samples.rbegin(), samples.rend(), loud);
  auto begin = std::size_t(first - samples.begin());
  auto end = samples.size() - std::size_t(last - samples.rbegin());
  begin = begin > kTrimMargin ? begin - kTrimMargin : 0;
  end = std::min(samples.size(), end + kTrimMargin);
  return samples.subspan(begin, end - begin);
}

void write_voice_wav(const fs::path& path, std::span<const float> samples) {
  const auto data_bytes = std::uint32_t(samples.size() * 2);
  const auto put32 = [](std::ofstream& out, std::uint32_t value) { out.write(reinterpret_cast<const char*>(&value), 4); };
  const auto put16 = [](std::ofstream& out, std::uint16_t value) { out.write(reinterpret_cast<const char*>(&value), 2); };
  auto temporary = path;
  temporary += ".part";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write the voice file " + path.filename().string());
    out.write("RIFF", 4);
    put32(out, 36 + data_bytes);
    out.write("WAVEfmt ", 8);
    put32(out, 16);
    put16(out, 1);  // PCM
    put16(out, 1);  // mono
    put32(out, kVoiceSampleRate);
    put32(out, kVoiceSampleRate * 2);
    put16(out, 2);
    put16(out, 16);
    out.write("data", 4);
    put32(out, data_bytes);
    std::vector<std::int16_t> pcm(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
      const float value = std::clamp(samples[i], -1.F, 1.F);
      pcm[i] = std::int16_t(std::lround(value * 32767.F));
    }
    out.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(pcm.size() * 2));
    out.close();
    if (!out) throw std::runtime_error("Cannot write the voice file " + path.filename().string());
  }
  std::error_code error;
  fs::rename(temporary, path, error);
  if (error) {
    fs::remove(temporary, error);
    throw std::runtime_error("Cannot write the voice file " + path.filename().string());
  }
}

struct VoiceSession::Impl final {
  explicit Impl(const VoiceInstall& install)
      : folder(install.folder),
        process(std::vector<fs::path>{"--kokoro", install.folder / "model.onnx", "--runtime", install.runtime_library}) {}

  ~Impl() {
    // Best effort: the process destructor then ends the worker.
    try {
      process.write(std::as_bytes(std::span(&kDepthAiEndTag, 1)));
    } catch (const std::exception&) {
    }
  }

  const VoiceG2p& g2p(bool british) {
    auto& slot = british ? british_g2p : american_g2p;
    if (!slot) {
      const auto prefix = std::string(british ? "gb" : "us");
      slot.emplace(VoiceDictionary::load(folder / (prefix + "_gold.json")),
                   VoiceDictionary::load(folder / (prefix + "_silver.json")), british);
    }
    return *slot;
  }

  const std::vector<float>& styles(std::string_view voice) {
    const auto found = voices.find(std::string(voice));
    if (found != voices.end()) return found->second;
    const auto path = folder / (std::string(voice) + ".bin");
    std::error_code error;
    if (fs::file_size(path, error) != kVoiceFileBytes || error) {
      throw std::runtime_error("The voice " + std::string(voice) + " is not installed");
    }
    std::vector<float> values(kStyleRows * kVoiceStyleSize);
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(values.data()), std::streamsize(kVoiceFileBytes));
    if (!in) throw std::runtime_error("Cannot read the voice " + std::string(voice));
    return voices.emplace(std::string(voice), std::move(values)).first->second;
  }

  template <typename T>
  void write_value(const T& value) {
    process.write(std::as_bytes(std::span(&value, 1)));
  }

  template <typename T>
  T read_value() {
    T value{};
    process.read(std::as_writable_bytes(std::span(&value, 1)));
    return value;
  }

  void await(std::uint8_t expected) {
    for (;;) {
      const auto tag = read_value<std::uint8_t>();
      if (tag == expected) return;
      if (tag == kDepthAiDeviceTag) {
        (void)read_depth_ai_text(process);
      } else if (tag == kDepthAiErrorTag) {
        throw std::runtime_error(read_depth_ai_text(process));
      } else {
        throw std::runtime_error("The voice worker sent invalid data");
      }
    }
  }

  std::vector<float> phrase(std::span<const std::int64_t> ids, const std::vector<float>& style_table, double speed) {
    // Kokoro's style depends on the phrase length: row n for n phonemes.
    const auto row = std::min(ids.size(), kStyleRows - 1);
    const auto style = std::span(style_table).subspan(row * kVoiceStyleSize, kVoiceStyleSize);
    write_value(kVoiceSpeakTag);
    write_value(std::uint32_t(ids.size()));
    process.write(std::as_bytes(ids));
    process.write(std::as_bytes(style));
    write_value(float(speed));
    await(kVoiceSamplesTag);
    const auto count = read_value<std::uint32_t>();
    if (count > kVoiceMaxSamples) throw std::runtime_error("The voice worker sent invalid data");
    std::vector<float> samples(count);
    process.read(std::as_writable_bytes(std::span(samples)));
    return samples;
  }

  // The whole line at one speed: pieces trimmed and joined by short pauses.
  std::vector<float> render(const std::vector<std::vector<std::int64_t>>& pieces, const std::vector<float>& style_table,
                            double speed, std::stop_token stop) {
    std::vector<float> line;
    const auto gap = std::size_t(kPieceGapSeconds / speed * kVoiceSampleRate);
    for (const auto& ids : pieces) {
      if (stop.stop_requested()) throw std::runtime_error("Cancelled");
      const auto samples = phrase(ids, style_table, speed);
      const auto spoken = voice_trim(samples);
      if (spoken.empty()) continue;
      if (!line.empty()) line.insert(line.end(), gap, 0.F);
      line.insert(line.end(), spoken.begin(), spoken.end());
    }
    return line;
  }

  fs::path folder;
  DepthAiProcess process;
  std::optional<VoiceG2p> american_g2p, british_g2p;
  std::map<std::string, std::vector<float>> voices;
};

VoiceSession::VoiceSession(const VoiceInstall& install) {
  std::error_code error;
  if (!fs::exists(install.folder / "model.onnx", error)) throw std::runtime_error("The voice model is not installed");
  if (!fs::exists(install.runtime_library, error)) throw std::runtime_error("The AI runtime is not installed");
  impl_ = std::make_unique<Impl>(install);
}

VoiceSession::~VoiceSession() = default;

VoiceLine VoiceSession::speak(std::string_view text, std::string_view voice, double target_seconds, std::stop_token stop) {
  if (!safe_voice_name(voice)) throw std::runtime_error("Unknown voice");
  // A cancelled job ends the worker, so a long phrase stops at once.
  const std::stop_callback cancel(stop, [this] { impl_->process.terminate(); });
  const auto& style_table = impl_->styles(voice);
  const auto converted = impl_->g2p(kokoro_voice_is_british(voice)).convert(text);
  std::vector<std::vector<std::int64_t>> pieces;
  for (const auto& chunk : voice_chunks(converted.phonemes, kStyleRows - 1)) {
    auto ids = voice_tokens(chunk);
    if (!ids.empty()) pieces.push_back(std::move(ids));
  }
  if (pieces.empty()) throw std::runtime_error("There are no words to speak");
  VoiceLine line;
  line.unknown_words = converted.unknown_words;
  try {
    line.samples = impl_->render(pieces, style_table, 1, stop);
    line.natural_seconds = seconds_of(line.samples.size());
    const auto speed = voice_fit_speed(line.natural_seconds, target_seconds);
    if (std::abs(speed - 1) > 1e-3) {
      line.speed = speed;
      line.samples = impl_->render(pieces, style_table, speed, stop);
      const auto measured = seconds_of(line.samples.size());
      const auto corrected = voice_corrected_speed(speed, measured, target_seconds);
      if (std::abs(measured - target_seconds) > kVoiceFitTolerance && std::abs(corrected - speed) > 1e-3) {
        line.speed = corrected;
        line.samples = impl_->render(pieces, style_table, corrected, stop);
      }
    }
  } catch (const std::exception&) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    throw;
  }
  if (target_seconds > 0) line.fits = seconds_of(line.samples.size()) <= target_seconds + kVoiceFitTolerance;
  return line;
}
}  // namespace vecto::application
