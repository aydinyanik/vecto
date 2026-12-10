#include "vecto/core/video_time_map.hpp"
#include "vecto/core/speed_integral.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
constexpr double kMinSpeed = .1, kMaxSpeed = 100000;
const AnimationTrack* active_track(const Document& document, const Uuid& owner, std::string_view property) {
  const auto* track = document.find_raw_only_animation_track(owner, property);
  return track && track->enabled && !track->keys.empty() ? track : nullptr;
}
double clip_fps(const Document& document, const Uuid& owner) {
  const auto* board = document.owning_artboard(owner);
  return board ? document.timeline(board->id).fps : document.timeline().fps;
}
double number_at(const AnimationTrack& track, double frame, double base) {
  const auto value = sample_track(track, frame);
  const auto* number = value ? std::get_if<double>(&*value) : nullptr;
  return number ? *number : base;
}
// Source seconds elapsed from clip start for Speed mode.
double speed_elapsed(const Document& document, const ImageIntent& image, const AnimationTrack* track, double timeline_seconds) {
  const auto& video = *image.video;
  if (!track) return (timeline_seconds - video.start_seconds) * std::clamp(video.retime.speed, kMinSpeed, kMaxSpeed) / 100;
  const double fps = clip_fps(document, image.id);
  return speed_track_integral(*track, video.start_seconds * fps, timeline_seconds * fps,
      video.retime.speed, kMinSpeed, kMaxSpeed) / (100 * fps);
}
} // namespace

std::optional<VideoTimeSample> video_time_sample(const Document& document, const ImageIntent& image, double t) {
  if (!image.video) return {};
  const auto& video = *image.video;
  const double out = video_source_out(video);
  if (t < video.start_seconds) return {};
  if (video.retime.mode == VideoRetimeMode::remap) {
    if (t >= video_clip_end(document, image)) return {};
    const auto* track = active_track(document, image.id, "retime.source_time");
    const double fps = clip_fps(document, image.id);
    double source = track ? number_at(*track, t * fps, video.retime.source_time) : video.retime.source_time;
    double velocity{};
    if (track) if (const auto derivative = sample_track_derivative(*track, t * fps)) velocity = *derivative * fps;
    const double last = std::max(video.source_in, std::nextafter(out, video.source_in));
    if (source < video.source_in || source > out ||
        (source <= video.source_in && velocity < 0.0) ||
        (source >= last && velocity > 0.0)) {
      velocity = 0.0;
    }
    source = std::clamp(source, video.source_in, last);
    return VideoTimeSample{source, velocity};
  }
  const auto* track = active_track(document, image.id, "retime.speed");
  const double source = video.source_in + speed_elapsed(document, image, track, t);
  if (!std::isfinite(source) || source >= out) return {};
  const double fps = clip_fps(document, image.id);
  const double speed = track ? number_at(*track, t * fps, video.retime.speed) : video.retime.speed;
  return VideoTimeSample{std::max(source, video.source_in), std::clamp(speed, kMinSpeed, kMaxSpeed) / 100};
}

std::optional<double> video_source_time(const Document& document, const ImageIntent& image, double t) {
  const auto sample = video_time_sample(document, image, t);
  return sample ? std::optional<double>{sample->source} : std::nullopt;
}

double video_clip_end(const Document& document, const ImageIntent& image) {
  if (!image.video) return 0;
  const auto& video = *image.video;
  const double span = std::max(0., video_source_out(video) - video.source_in);
  if (video.retime.mode == VideoRetimeMode::remap) return video.start_seconds + span;
  const auto* track = active_track(document, image.id, "retime.speed");
  if (!track) return video.start_seconds + span * 100 / std::clamp(video.retime.speed, kMinSpeed, kMaxSpeed);
  // The integral is monotonic (speed is strictly positive): bracket, then bisect.
  double low = video.start_seconds, high = video.start_seconds + span * 100 / kMaxSpeed;
  for (double step = std::max(span, 1e-3); speed_elapsed(document, image, track, high) < span; step *= 2) {
    low = high; high += step;
    if (high - video.start_seconds > span * 100 / kMinSpeed) break;
  }
  for (int i = 0; i < 48 && high - low > 1e-9; ++i) {
    const double middle = (low + high) * .5;
    (speed_elapsed(document, image, track, middle) < span ? low : high) = middle;
  }
  return high;
}

std::shared_ptr<const VideoTimeTable> VideoTimeTable::compile(const Document& document, const ImageIntent& image) {
  if (!image.video) return {};
  auto table = std::make_shared<VideoTimeTable>();
  const auto& video = *image.video;
  table->start_ = video.start_seconds;
  table->end_ = video_clip_end(document, image);
  table->in_ = video.source_in;
  table->last_ = std::max(video.source_in, std::nextafter(video_source_out(video), video.source_in));
  const auto* speed = active_track(document, image.id, "retime.speed");
  if (video.retime.mode == VideoRetimeMode::speed && !speed) {
    table->rate_ = std::clamp(video.retime.speed, kMinSpeed, kMaxSpeed) / 100;
    return table;
  }
  // Bounded knot count: long clips coarsen the step instead of growing without limit.
  constexpr std::size_t kMaxKnots = 1u << 22;
  const double fps = clip_fps(document, image.id);
  const double span = std::max(0., table->end_ - table->start_);
  table->step_ = std::max(1 / (fps * 4), span / double(kMaxKnots - 2));
  const auto count = static_cast<std::size_t>(std::ceil(span / table->step_)) + 2;
  table->source_.resize(count); table->velocity_.resize(count);
  double source = video.source_in;
  for (std::size_t k = 0; k < count; ++k) {
    const double t = table->start_ + double(k) * table->step_;
    if (video.retime.mode == VideoRetimeMode::remap) {
      const auto sample = video_time_sample(document, image, std::min(t, std::nextafter(table->end_, table->start_)));
      table->source_[k] = sample ? sample->source : video.source_in;
      table->velocity_[k] = sample ? sample->velocity : 0;
    } else {
      if (k) source += speed_track_integral(*speed, (t - table->step_) * fps, t * fps,
          video.retime.speed, kMinSpeed, kMaxSpeed) / (100 * fps);
      table->source_[k] = source;
      table->velocity_[k] = std::clamp(number_at(*speed, t * fps, video.retime.speed), kMinSpeed, kMaxSpeed) / 100;
    }
  }
  return table;
}

std::optional<double> VideoTimeTable::source(double t) const noexcept {
  if (!(t >= start_ && t < end_)) return {};
  if (source_.empty()) return std::min(in_ + (t - start_) * rate_, last_);
  const double position = (t - start_) / step_;
  const auto k = std::min(static_cast<std::size_t>(position), source_.size() - 2);
  const double u = position - double(k), u2 = u * u, u3 = u2 * u;
  const double value = (2*u3 - 3*u2 + 1) * source_[k] + (u3 - 2*u2 + u) * velocity_[k] * step_ +
      (-2*u3 + 3*u2) * source_[k + 1] + (u3 - u2) * velocity_[k + 1] * step_;
  return std::clamp(value, in_, last_);
}

bool video_retimed(const Document& document, const ImageIntent& image) {
  if (!image.video) return false;
  const auto& retime = image.video->retime;
  return retime.mode == VideoRetimeMode::remap || retime.speed != 100 ||
      active_track(document, image.id, "retime.speed");
}
} // namespace vecto::core
