#pragma once
#include "vecto/core/document.hpp"
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
// The single authority mapping timeline seconds to a clip's source seconds.
// velocity is d(source)/d(timeline): retime interpolation, motion blur and
// varispeed audio share it. Unit-rate clips reproduce video_source_time exactly.
struct VideoTimeSample final {
  double source{};
  double velocity{1};
};
[[nodiscard]] std::optional<VideoTimeSample> video_time_sample(
    const Document&, const ImageIntent&, double timeline_seconds);
[[nodiscard]] std::optional<double> video_source_time(const Document&, const ImageIntent&, double timeline_seconds);
// Exclusive timeline end of the clip. Speed clips end where the integrated source
// reaches Source Out; Time Remap clips keep the unit-rate length.
[[nodiscard]] double video_clip_end(const Document&, const ImageIntent&);
// Compiled, immutable mapping for sample-accurate consumers such as the audio
// callback: no allocation or document access per lookup. Retimed clips use cubic
// Hermite knots (source seconds + velocity) at a quarter timeline frame.
class VideoTimeTable final {
 public:
  [[nodiscard]] static std::shared_ptr<const VideoTimeTable> compile(const Document&, const ImageIntent&);
  [[nodiscard]] std::optional<double> source(double timeline_seconds) const noexcept;
  [[nodiscard]] double start() const noexcept { return start_; }
  [[nodiscard]] double end() const noexcept { return end_; }
 private:
  double start_{}, end_{}, in_{}, last_{}, rate_{1}, step_{};
  std::vector<double> source_, velocity_;
};
// True when the clip samples source time at anything other than unit rate.
[[nodiscard]] bool video_retimed(const Document&, const ImageIntent&);
} // namespace vecto::core
