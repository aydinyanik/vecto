#pragma once
#include "vecto/core/source_frame.hpp"
#include "vecto/core/match_const.hpp"
#include <concepts>
#include "vecto/core/editorial_intent.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <stop_token>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
struct ImagePixels;
// Authored clip retime. Speed integrates over timeline time (it is never
// instantaneous speed * elapsed); Time Remap samples source seconds directly.
// Interpolation synthesizes fractional source times from neighboring frames.
enum class VideoRetimeMode : std::uint8_t { speed, remap };
enum class VideoInterpolation : std::uint8_t { nearest, blend, optical_flow };
enum class VideoFlowQuality : std::uint8_t { fast, balanced, best };
enum class VideoMotionRange : std::uint8_t { small, medium, large };
struct VideoRetime final {
  VideoRetimeMode mode{VideoRetimeMode::speed};
  double speed{100};       // percent of source rate
  double source_time{};    // source seconds (Time Remap)
  VideoInterpolation interpolation{VideoInterpolation::nearest};
  VideoFlowQuality quality{VideoFlowQuality::balanced};
  VideoMotionRange range{VideoMotionRange::medium};
  double smoothness{50};   // percent
  bool cut_detect{true};
  double cut_threshold{50}; // percent
  // Skip repeated source frames (e.g. 24p film delivered at 30 fps) and space the
  // unique frames evenly in time, so retimed motion stays uniform.
  bool remove_duplicates{true};
  double shutter_angle{};  // degrees; 0 disables flow motion blur
  double blur_samples{8};
  friend bool operator==(const VideoRetime&, const VideoRetime&) = default;
};
struct VideoRetimeNumber final {
  std::string_view id, label;
  double VideoRetime::*member;
  double low, high, step;
  bool integer{};
};
inline constexpr std::array kVideoRetimeNumbers{
    VideoRetimeNumber{"retime.speed", "Speed (%)", &VideoRetime::speed, .1, 100000, 1},
    VideoRetimeNumber{"retime.source_time", "Source Time (s)", &VideoRetime::source_time, 0, 1000000, .01},
    VideoRetimeNumber{"retime.smoothness", "Smoothness (%)", &VideoRetime::smoothness, 0, 100, 1},
    VideoRetimeNumber{"retime.cut_threshold", "Cut Threshold (%)", &VideoRetime::cut_threshold, 0, 100, 1},
    VideoRetimeNumber{"retime.shutter_angle", "Shutter Angle", &VideoRetime::shutter_angle, 0, 720, 1},
    VideoRetimeNumber{"retime.blur_samples", "Blur Samples", &VideoRetime::blur_samples, 2, 32, 1, true}};
inline const VideoRetimeNumber* video_retime_number(std::string_view id) noexcept {
  for (const auto& spec : kVideoRetimeNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
struct VideoRetimeBool final {
  std::string_view id, label;
  bool VideoRetime::*member;
};
inline constexpr std::array kVideoRetimeBools{
    VideoRetimeBool{"retime.cut_detect", "Scene Cut Detection", &VideoRetime::cut_detect},
    VideoRetimeBool{"retime.remove_duplicates", "Remove Duplicate Frames", &VideoRetime::remove_duplicates}};
inline const VideoRetimeBool* video_retime_bool(std::string_view id) noexcept {
  for (const auto& spec : kVideoRetimeBools) if (spec.id == id) return &spec;
  return nullptr;
}
struct VideoRetimeChoice final {
  std::string_view id, label;
  std::array<std::string_view, 3> names;
  std::size_t count;
};
inline constexpr std::array kVideoRetimeChoices{
    VideoRetimeChoice{"retime.mode", "Retime Mode", {"Speed", "Time Remap", ""}, 2},
    VideoRetimeChoice{"retime.interpolation", "Frame Interpolation", {"Nearest", "Frame Blend", "Optical Flow"}, 3},
    VideoRetimeChoice{"retime.quality", "Flow Quality", {"Fast", "Balanced", "Best"}, 3},
    VideoRetimeChoice{"retime.range", "Motion Range", {"Small", "Medium", "Large"}, 3}};
inline const VideoRetimeChoice* video_retime_choice(std::string_view id) noexcept {
  for (const auto& spec : kVideoRetimeChoices) if (spec.id == id) return &spec;
  return nullptr;
}
inline std::uint8_t* video_retime_choice_value(VideoRetime& retime, std::string_view id) noexcept {
  if (id == "retime.mode") return reinterpret_cast<std::uint8_t*>(&retime.mode);
  if (id == "retime.interpolation") return reinterpret_cast<std::uint8_t*>(&retime.interpolation);
  if (id == "retime.quality") return reinterpret_cast<std::uint8_t*>(&retime.quality);
  if (id == "retime.range") return reinterpret_cast<std::uint8_t*>(&retime.range);
  return nullptr;
}
inline std::uint8_t video_retime_choice_index(const VideoRetime& retime, std::string_view id) noexcept {
  auto copy = retime;
  const auto* value = video_retime_choice_value(copy, id);
  return value ? *value : 0;
}
inline std::optional<std::uint8_t> parse_video_retime_choice(std::string_view id, std::string_view name) noexcept {
  const auto* spec = video_retime_choice(id);
  if (!spec) return {};
  for (std::size_t i = 0; i < spec->count; ++i) if (spec->names[i] == name) return static_cast<std::uint8_t>(i);
  return {};
}
inline bool is_video_retime_property(std::string_view id) noexcept {
  return video_retime_number(id) || video_retime_choice(id) || video_retime_bool(id);
}
inline bool valid_video_retime(const VideoRetime& retime) noexcept {
  for (const auto& spec : kVideoRetimeNumbers) {
    const auto value = retime.*spec.member;
    if (!std::isfinite(value) || value < spec.low || value > spec.high) return false;
  }
  for (const auto& spec : kVideoRetimeChoices)
    if (video_retime_choice_index(retime, spec.id) >= spec.count) return false;
  return true;
}
// Intrinsic source metadata, not authored animation parameters. Video uses the
// existing raster object's animatable size, transform, appearance and visibility.
struct VideoIntent final {
  double duration_seconds{};
  double frames_per_second{};
  // Unit-rate clip instance mapping; structural timing edits are not keyable.
  double start_seconds{}, source_in{}, source_out{};
  std::string take_id, input_digest;
  bool cursor_baked{};
  std::optional<EditorialMedia> editorial;
  VideoRetime retime;
  bool has_audio{}; // Intrinsic stream capability, refreshed when media is prepared.
  // Structural source routing: OTIO video tracks leave sound to their audio tracks.
  bool embedded_audio{true};
  friend bool operator==(const VideoIntent&, const VideoIntent&) = default;
};
inline double video_source_out(const VideoIntent& video) {
  return video.source_out > 0 ? video.source_out : video.duration_seconds;
}
template <class V> requires std::same_as<std::remove_const_t<V>, VideoIntent>
match_const_t<V, double>* video_timing_parameter(V& video, std::string_view id) {
  if (id == "video.start") return &video.start_seconds;
  if (id == "video.in") return &video.source_in;
  if (id == "video.out") return &video.source_out;
  return nullptr;
}
// Runtime analysis of a decoded source, never authored or serialized: the begin
// times of its unique (non-repeated) samples and evenly re-spaced presentation
// times for them. Empty when the source has no repeated frames.
struct VideoCadence final {
  bool ready{};
  std::vector<double> begins, times;
};
// The frames of an image sequence as its folder holds them now; runtime state, never authored.
struct ImageSequenceReport final {
  std::size_t frames{};               // Frames of the clip's range.
  std::vector<std::int64_t> missing;  // File numbers in that range without a readable file.
  std::size_t beyond{};               // Newer frames past the range; Update Image takes them in.
  // File numbers with NaN/Inf pixels and their counts, as decoded this session, and the
  // present files not decoded yet (Scan Frames in NaN Cleanup checks them).
  std::vector<std::pair<std::int64_t, std::uint64_t>> defective;
  std::vector<std::int64_t> unchecked;
};
// Thrown when the process's decoded-frame residency budget is exhausted: a
// shortage while other readers hold frames, not a decode failure.
class VideoFrameBudgetExhausted final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};
// An exact, lane-owned sampler. Calls are ordered by its owner; implementations
// use the caller's worker rather than creating another thread pool.
class VideoFrameReader {
 public:
  virtual ~VideoFrameReader() = default;
  virtual std::shared_ptr<const ImagePixels> frame(double seconds) = 0;
};
// Disposable codec-owned cache. Interactive requests never wait for decoding and
// may hold a recently completed preview; final evaluation requests the exact
// sample. No native handles enter intent.
class VideoFrameSource {
 public:
  virtual ~VideoFrameSource() = default;
  // A held preview is drawable, but must not be retained as the requested frame.
  virtual std::shared_ptr<const ImagePixels> frame(double seconds, bool wait, bool* exact = nullptr) = 0;
  // Renderers can consume immutable GPU frames without forcing CPU conversion.
  virtual std::shared_ptr<const ImagePixels> render_frame(double seconds, bool wait, bool* exact = nullptr,
                                                        std::stop_token = {}) {
    return frame(seconds, wait, exact);
  }
  // Temporal FX history on the canvas: decodes `seconds` exactly in the background. A later
  // non-waiting render_frame returns that sample as exact, and revision() changes once the
  // requests are decoded, so pending captures retry. Sources without a background decoder
  // ignore it.
  virtual void request_exact(double /*seconds*/) {}
  // Unknown/stateful sources stay ordered. A supported factory may still decline
  // an additional lane when its decoder memory budget is exhausted.
  virtual bool supports_parallel_cache() const noexcept { return false; }
  virtual std::shared_ptr<VideoFrameReader> make_cache_reader() const { return {}; }
  // Independent CPU-only inspection lane; adapters can downscale before pixel conversion.
  virtual std::shared_ptr<VideoFrameReader> make_preview_reader(std::stop_token = {}, unsigned /*max_side*/ = 720) const {
    return make_cache_reader();
  }
  // Exact full-resolution CPU analysis frames. Codec threads beyond the caller's
  // own run on a CPU lease the reader holds (none when the budget is exhausted).
  virtual std::shared_ptr<VideoFrameReader> make_analysis_reader(std::stop_token = {}) const { return {}; }
  // The same exact frames for requests in decreasing time order (backward
  // tracking): the span before a request is decoded forward once and kept (at
  // most `frames` frames; 0: as many as its memory budget allows) instead of a
  // keyframe seek for every frame. Null when the source has no such reader.
  virtual std::shared_ptr<VideoFrameReader> make_reverse_analysis_reader(std::stop_token = {}, std::size_t /*frames*/ = 0) const { return {}; }
  // The analysis reader of a job the user started (point tracking, Surface Track, Camera Track):
  // forward, or reverse with `reverse_frames` (see make_reverse_analysis_reader). Playback cache
  // lanes, previews and evaluation-driven analysis (an Optical Flow Field's lanes, which use
  // make_analysis_reader) are optional readers that can never refuse a job's reader. Sources without
  // that distinction answer with their ordinary analysis readers.
  virtual std::shared_ptr<VideoFrameReader> make_job_reader(std::stop_token stop = {}, std::optional<std::size_t> reverse_frames = {}) const {
    if (reverse_frames) return make_reverse_analysis_reader(stop, *reverse_frames);
    return make_analysis_reader(stop);
  }
  // A decoded sample shown from another lane (e.g. a cached playback frame).
  // Interactive requests then resolve it immediately instead of presenting a
  // stale held preview when playback stops.
  virtual void adopt(const std::shared_ptr<const ImagePixels>& /*pixels*/) {}
  // Duplicate-frame analysis. Null when unsupported; otherwise not ready until a
  // background scan completes (revision() then advances). wait blocks for it until `stop` is requested
  // (a cancelled background run then gets the pending cadence).
  virtual std::shared_ptr<const VideoCadence> cadence(bool /*wait*/, std::stop_token /*stop*/ = {}) { return {}; }
  virtual std::optional<SourceImageDomain> analysis_domain() const { return {}; }
  // The frame number at source time zero that decoded frames carry (SourceFrameId::origin_pts,
  // e.g. an image sequence's first file number), without decoding; none when unknown.
  virtual std::optional<std::int64_t> frame_origin() const { return {}; }
  // Null unless the source is an image sequence.
  virtual std::optional<ImageSequenceReport> sequence_report() const { return {}; }
  // Advances when the frames on disk change what an already evaluated time shows.
  virtual std::uint64_t content_revision() const noexcept { return 0; }
  virtual std::uint64_t revision() const noexcept = 0;
  virtual std::string error() const = 0;
};
} // namespace vecto::core
