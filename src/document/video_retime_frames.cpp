#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// Fractions this close to a sample select it directly: no pair, no flow work.
constexpr double kExactFraction = 1. / 1024;
} // namespace

VideoFrameCorrespondence video_cadence_correspondence(double source, bool remove, const VideoCadence* cadence) {
  VideoFrameCorrespondence result; result.active = true; result.source = source;
  result.pending = remove && cadence && !cadence->ready;
  result.respaced = remove && cadence && cadence->ready && cadence->times.size() >= 2 &&
      cadence->begins.size() == cadence->times.size() && source < cadence->times.back();
  if (result.respaced) {
    const auto& times = cadence->times;
    const auto found = std::upper_bound(times.begin(), times.end(), source) - times.begin() - 1;
    const auto k = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(found, 0, std::ptrdiff_t(times.size()) - 1));
    result.source = cadence->begins[k];
    if (k + 1 < times.size()) { result.begin = times[k]; result.end = times[k + 1]; result.next = cadence->begins[k + 1]; }
  }
  return result;
}
VideoFrameCorrespondence video_frame_correspondence(const Document& document, const ImageIntent& image,
    double timeline_seconds, const VideoCadence* cadence) {
  const auto mapped = video_time_sample(document, image, timeline_seconds);
  return mapped ? video_cadence_correspondence(mapped->source, image.video->retime.remove_duplicates, cadence) : VideoFrameCorrespondence{};
}

RetimedFrame retimed_video_frame(const Document& document, const ImageIntent& image, double timeline_seconds,
    double timeline_fps, bool final_quality, const VideoSampleFetch& fetch, const VideoCadence* cadence) {
  RetimedFrame result;
  const auto mapped = video_time_sample(document, image, timeline_seconds);
  if (!mapped) return result;
  result.active = true;
  const auto& retime = image.video->retime;
  // Duplicate removal maps source time onto the evenly re-spaced unique samples.
  // Beyond the analyzed range (e.g. an undecodable tail) the source plays as is.
  const auto correspondence = video_cadence_correspondence(mapped->source, retime.remove_duplicates, cadence);
  const bool respace = correspondence.respaced;
  // While the source is still being analyzed, frames draw normally but stay pending.
  const bool analyzing = correspondence.pending;
  const double source = mapped->source;
  const double a_time = correspondence.source;
  double b_time = correspondence.next, begin = correspondence.begin, end = correspondence.end;
  bool exact = true;
  result.pixels = fetch(a_time, exact);
  result.exact = exact && result.pixels && !analyzing;
  const auto& a = result.pixels;
  if (!a || retime.interpolation == VideoInterpolation::nearest) return result;
  if (respace) {
    if (!(end > begin)) return result;  // last unique sample: hold
  } else {
    begin = a->frame_begin; end = a->frame_end;
    if (!(end > begin)) {
      // Sources without timestamps fall back to the nominal frame grid.
      const double fps = image.video->frames_per_second;
      if (!(fps > 0)) return result;
      begin = std::floor(source * fps + 1e-9) / fps; end = begin + 1 / fps;
    }
    b_time = end;
  }
  const double step = end - begin;
  const double fraction = std::clamp((source - begin) / step, 0., 1.);
  const double shutter = retime.interpolation == VideoInterpolation::optical_flow && timeline_fps > 0
      ? retime.shutter_angle / 360 * std::abs(mapped->velocity) / timeline_fps / step : 0.;
  const bool blur = shutter > 1e-3;
  if (!blur && fraction < kExactFraction) return result;
  bool next_exact = true;
  auto b = fetch(b_time, next_exact);
  // A held interactive preview is not frame B: draw A for now, but mark the frame
  // pending so it re-renders once B decodes and is never cached as complete.
  if (!next_exact) { result.exact = false; return result; }
  // The final sample has no successor; hold it.
  if (!b || b == a || (b->frame_end > b->frame_begin && b->frame_begin + 1e-6 < b_time)) return result;
  if (!blur && fraction > 1 - kExactFraction) { result.pixels = std::move(b); return result; }
  if (respace) {
    const auto next = std::upper_bound(cadence->begins.begin(), cadence->begins.end(), b_time + 1e-6);
    if (next != cadence->begins.end()) result.prefetch = *next;
  } else if (b->frame_end > b->frame_begin) result.prefetch = b->frame_end;
  auto draw = std::make_shared<VideoRetimeDraw>();
  draw->next = std::move(b);
  draw->fraction = static_cast<float>(fraction);
  draw->interpolation = retime.interpolation;
  draw->quality = retime.quality;
  draw->range = retime.range;
  draw->smoothness = static_cast<float>(retime.smoothness / 100);
  draw->cut_detect = retime.cut_detect;
  draw->cut_threshold = static_cast<float>(retime.cut_threshold / 100);
  draw->shutter = static_cast<float>(shutter);
  draw->blur_samples = static_cast<int>(std::lround(retime.blur_samples));
  draw->final_quality = final_quality;
  draw->media = image.digest;
  result.retime = std::move(draw);
  return result;
}
} // namespace vecto::core
