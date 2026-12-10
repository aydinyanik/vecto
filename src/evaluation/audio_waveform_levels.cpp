#include "audio_waveform_levels.hpp"
#include "audio_waveform_gain.hpp"
#include "vecto/core/audio_stream.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// Sparse source lookups avoid VideoTimeTable's clip-length knot array. Remap
// intervals include key boundaries, bounded derivative refinement and tails.
SoundWaveformBucket peaks(const Document& d, const ImageIntent& image, const SoundAudioData& data,
    double first, double last, double end, double fps) {
  last = std::min(last, end);
  const auto* track = image.video->retime.mode == VideoRetimeMode::remap ?
      d.find_raw_only_animation_track(image.id, "retime.source_time") : nullptr;
  if (track && !track->enabled) track = nullptr;
  const auto interval = [&](double begin, double finish, std::optional<std::size_t> tail) {
    finish = std::nextafter(finish, begin);
    const auto a = video_time_sample(d, image, begin), b = video_time_sample(d, image, finish);
    if (!a || !b) return SoundWaveformBucket{};
    auto low = std::min(a->source, b->source), high = std::max(a->source, b->source);
    const auto include = [&](double time) {
      if (const auto value = video_time_sample(d, image, time)) {
        low = std::min(low, value->source); high = std::max(high, value->source);
      }
    };
    if (track) {
      auto previous = begin;
      auto derivative = sample_track_derivative(*track, previous * fps).value_or(0.);
      for (int step = 1; step <= 16; ++step) {
        const auto time = std::lerp(begin, finish, double(step) / 16.);
        const auto next = sample_track_derivative(*track, time * fps).value_or(0.);
        include(time);
        if (derivative * next < 0.) {
          auto l = previous, r = time;
          for (int iteration = 0; iteration < 32; ++iteration) {
            const auto middle = (l + r) * .5;
            const auto slope = sample_track_derivative(*track, middle * fps).value_or(0.);
            (slope * derivative > 0. ? l : r) = middle;
          }
          include((l + r) * .5);
        }
        previous = time; derivative = next;
      }
      if (tail) {
        if (const auto extremum = animation_tail_extremum(*track, *tail))
          if (extremum->x / fps >= begin && extremum->x / fps <= finish) include(extremum->x / fps);
      }
    }
    high = std::max(high, low + 1. / std::max(1u, data.sample_rate));
    return sound_peak_range(data, low, high).value_or(SoundWaveformBucket{});
  };
  if (!track) return interval(first, last, {});
  auto at = std::upper_bound(track->keys.begin(), track->keys.end(), first * fps,
      [](double frame, const AnimationKey& key) { return frame < key.frame; });
  std::optional<SoundWaveformBucket> result;
  for (auto begin = first; begin < last;) {
    const auto finish = at == track->keys.end() ? last : std::min(last, at->frame / fps);
    const auto tail = at == track->keys.begin() ? std::nullopt :
        std::optional<std::size_t>(std::size_t(at - track->keys.begin() - 1));
    const auto bucket = interval(begin, finish, tail);
    if (!result) result = bucket;
    else { result->minimum = std::min(result->minimum, bucket.minimum); result->maximum = std::max(result->maximum, bucket.maximum); }
    begin = finish;
    if (at != track->keys.end()) ++at;
  }
  return result.value_or(SoundWaveformBucket{});
}
}
AudioWaveformLevels::AudioWaveformLevels(const Document& d, const ImageIntent& image,
    double start, double end, double fps, std::span<const double> centers, std::stop_token stop)
    : document_(d), image_(image), start_(start), end_(end), fps_(fps) {
  const auto data = image.audio_source;
  peaks_ = data && data->stream ? data->stream->peaks() : data;
  gain_ = std::make_unique<AudioWaveformGain>(d, image.id, start, end, fps, centers, stop);
}
AudioWaveformLevels::~AudioWaveformLevels() = default;
bool AudioWaveformLevels::pending() const noexcept { return !peaks_ || peaks_->peaks.empty(); }
AudioClipLevelSample AudioWaveformLevels::sample(double first, double last, double center) {
  AudioClipLevelSample result;
  result.seconds = center; result.effective_gain = gain_->at(center);
  first = std::max(first, start_); last = std::min(last, end_);
  if (pending() || !(last > first)) return result;
  const auto bucket = peaks(document_, image_, *peaks_, first, last, end_, fps_);
  result.source_minimum = bucket.minimum; result.source_maximum = bucket.maximum;
  result.minimum = float(bucket.minimum * result.effective_gain);
  result.maximum = float(bucket.maximum * result.effective_gain);
  result.clips = std::max(std::abs(double(bucket.minimum)), std::abs(double(bucket.maximum))) * result.effective_gain > 1.;
  return result;
}
}
