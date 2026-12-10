#include "vecto/core/sound_audio_preview.hpp"
#include "sound_pcm.hpp"
#include <algorithm>
#include <utility>

namespace vecto::core {
std::array<float, 2> sound_pcm_at(const SoundAudioData& data, double seconds) noexcept {
  std::array<float, 2> result{};
  if (!std::isfinite(seconds) || seconds < 0 || seconds >= data.duration || !data.sample_rate ||
      data.channels < 1 || data.channels > 2 || !data.pcm_bits) return result;
  const auto stride = data.channels * (data.pcm_bits / 8);
  if (!stride || data.pcm.size() < stride) return result;
  const auto frames = data.pcm.size() / stride;
  const double position = seconds * data.sample_rate;
  const auto first = std::min(static_cast<std::size_t>(position), frames - 1);
  const auto next = std::min(first + 1, frames - 1);
  const double fraction = position - std::floor(position);
  for (std::size_t channel = 0; channel < 2; ++channel) {
    const auto byte = std::min(channel, std::size_t(data.channels - 1)) * (data.pcm_bits / 8);
    const double a = decode_sound_pcm(data.pcm, first * stride + byte, data.pcm_bits, data.pcm_format);
    const double b = decode_sound_pcm(data.pcm, next * stride + byte, data.pcm_bits, data.pcm_format);
    const double value = a + (b - a) * fraction;
    result[channel] = std::isfinite(value) ? static_cast<float>(std::clamp(value, -1.0, 1.0)) : 0.0f;
  }
  return result;
}
void SoundPreviewCursor::follow(std::shared_ptr<const SoundAudioData> data,
                               const SoundAudioIntent& intent, double seconds, bool playing) {
  if (!std::isfinite(seconds) || !data || data->pcm.empty()) { clear(); return; }
  const bool source_changed = data_ != data || offset_ != intent.offset_seconds || loop_ != intent.loop ||
      trim_start_ != intent.trim_start || trim_end_ != intent.trim_end;
  const bool moved = initialized_ && seconds != last_time_;
  const bool was_playing = playing_;
  if (!initialized_ || source_changed || playing != playing_ ||
      (moved && (!playing || seconds < last_time_ || std::abs(seconds - cursor_) > 0.075))) {
    cursor_ = seconds; attack_ = 0.005;
  }
  if (playing || was_playing || source_changed) scrub_left_ = 0.0;
  else if (moved) scrub_left_ = 0.09;
  data_ = std::move(data); offset_ = intent.offset_seconds; loop_ = intent.loop;
  trim_start_ = intent.trim_start; trim_end_ = intent.trim_end;
  last_time_ = seconds; playing_ = playing; initialized_ = true;
}
void SoundPreviewCursor::clear() noexcept {
  data_.reset(); playing_ = initialized_ = false; scrub_left_ = attack_ = 0.0;
}
void SoundPreviewCursor::audition(double seconds, double length) noexcept {
  if (!data_ || playing_ || !std::isfinite(seconds) || !std::isfinite(length) || length <= 0) return;
  cursor_ = seconds; attack_ = 0.005; scrub_left_ = std::min(length, 600.0);
}
void SoundPreviewCursor::render(std::span<float> stereo, std::uint32_t rate) noexcept {
  std::fill(stereo.begin(), stereo.end(), 0.0f);
  if (!rate || !audible()) return;
  const double step = 1.0 / rate;
  const double length = std::min(trim_end_, data_->duration) - trim_start_;
  for (std::size_t i = 0; i + 1 < stereo.size() && audible(); i += 2) {
    double seconds = cursor_ - offset_;
    if (seconds >= 0 && loop_ && length > 0) seconds = std::fmod(seconds, length);
    const auto sample = seconds >= 0 && seconds < length ? sound_pcm_at(*data_, trim_start_ + seconds) : std::array<float, 2>{};
    double gain = 1.0 - std::clamp(attack_ / 0.005, 0.0, 1.0);
    if (!playing_) gain *= std::clamp(scrub_left_ / 0.01, 0.0, 1.0);
    stereo[i] = static_cast<float>(sample[0] * gain);
    stereo[i + 1] = static_cast<float>(sample[1] * gain);
    cursor_ += step; attack_ = std::max(0.0, attack_ - step);
    if (!playing_) scrub_left_ = std::max(0.0, scrub_left_ - step);
  }
}
} // namespace vecto::core
