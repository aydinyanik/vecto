#include "vecto/core/sound_beat_analysis.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
double sound_map_beat_at(std::span<const SoundBeatMarker> points, double seconds) noexcept {
  if (points.size() < 2 || !std::isfinite(seconds)) return std::numeric_limits<double>::quiet_NaN();
  auto right = std::upper_bound(points.begin(), points.end(), seconds,
      [](double t, const auto& point) { return t < point.time; });
  const auto index = std::clamp<std::size_t>(static_cast<std::size_t>(right - points.begin()), 1, points.size() - 1);
  return double(index - 1) + (seconds - points[index - 1].time) / (points[index].time - points[index - 1].time);
}
double sound_map_time_at(std::span<const SoundBeatMarker> points, double beat) noexcept {
  if (points.size() < 2 || !std::isfinite(beat)) return std::numeric_limits<double>::quiet_NaN();
  const auto index = static_cast<std::size_t>(std::clamp(std::floor(beat), 0.0, double(points.size() - 2)));
  return points[index].time + (beat - double(index)) * (points[index + 1].time - points[index].time);
}
std::vector<SoundBeatTick> sound_beat_grid(const SoundRhythmIntent& rhythm,
    double first_seconds, double last_seconds, std::size_t maximum, std::span<const SoundBeatMarker> markers) {
  std::vector<SoundBeatTick> result;
  if (!valid_sound_rhythm(rhythm) || !std::isfinite(first_seconds) || !std::isfinite(last_seconds) ||
      last_seconds < first_seconds || !maximum) return result;
  maximum = std::min<std::size_t>(maximum, 2048);
  const bool mapped = rhythm.timing == SoundRhythmTiming::beat_map;
  if (mapped && markers.size() < 2) return result;
  const double period = 60.0 / rhythm.bpm, anchor = rhythm.offset_beats * period;
  const auto beat_at = [&](double seconds) { return (mapped ? sound_map_beat_at(markers, seconds) : seconds / period) - rhythm.offset_beats; };
  double first = std::max(0.0, std::ceil(beat_at(first_seconds) - 1e-9));
  const double last = std::floor(beat_at(last_seconds) + 1e-9);
  if (last < first || last > double(std::numeric_limits<std::int64_t>::max() / 2)) return result;
  double stride = 1;
  if (last - first + 1 > maximum) {
    stride = std::ceil((last - first + 1) / (maximum * double(rhythm.beats_per_bar))) * rhythm.beats_per_bar;
    first = std::ceil(first / stride) * stride;
  }
  for (double index = first; index <= last && result.size() < maximum; index += stride) {
    const auto integer = static_cast<std::int64_t>(index);
    result.push_back({mapped ? sound_map_time_at(markers, index + rhythm.offset_beats) : anchor + index * period,
                      integer, integer % rhythm.beats_per_bar == 0});
  }
  return result;
}
std::optional<double> sound_tap_tempo(std::span<const double> taps) {
  if (taps.size() < 3) return {};
  std::vector<double> intervals;
  const auto start = taps.size() > 8 ? taps.size() - 8 : 0;
  for (std::size_t i = start + 1; i < taps.size(); ++i) {
    const double interval = taps[i] - taps[i - 1];
    if (!std::isfinite(interval) || interval <= 0) return {};
    intervals.push_back(interval);
  }
  std::sort(intervals.begin(), intervals.end());
  const auto middle = intervals.size() / 2;
  const double period = intervals.size() % 2 ? intervals[middle] : (intervals[middle - 1] + intervals[middle]) / 2;
  const double bpm = 60.0 / period;
  return bpm >= 1.0 && bpm <= 999.0 ? std::optional{bpm} : std::nullopt;
}
} // namespace vecto::core
