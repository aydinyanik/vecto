#include "vecto/core/video_time_map.hpp"
#include "vecto/core/node_graph_clip_timing.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include <cmath>
#include <cstdio>

namespace vecto::core {
std::vector<GraphWriteProperty> graph_clip_timing_outputs() {
  using T = AnimationValueType;
  return {
      {"record_tc", "Record Timecode", 0, 0, T::text, {}, "Timecode"},
      {"source_tc", "Source Timecode", 0, 0, T::text, {}, "Timecode"},
      {"clip_name", "Shot Name", 0, 0, T::text, {}, "Clip"},
      {"clip_frame", "Frame in Shot", 0, 100000000, T::integer, {}, "Clip"},
      {"clip_length", "Shot Length · Frames", 0, 100000000, T::integer, {}, "Clip"},
      {"frames_remaining", "Frames to Cut", 0, 100000000, T::integer, {}, "Clip"},
      {"fps", "Frame Rate", 0, 1000, T::number, {}, "Clip"},
  };
}
std::string graph_timecode(double seconds, double fps) {
  const auto rate = std::max<std::int64_t>(1, std::llround(fps));
  auto frames = std::llround(seconds * fps);
  const bool negative = frames < 0;
  if (negative) frames = -frames;
  const auto ff = frames % rate, total = frames / rate;
  char text[48];
  std::snprintf(text, sizeof text, "%s%02lld:%02lld:%02lld:%02lld", negative ? "-" : "", static_cast<long long>(total / 3600),
                static_cast<long long>(total / 60 % 60), static_cast<long long>(total % 60), static_cast<long long>(ff));
  return text;
}
std::optional<GraphValue> graph_clip_timing(const Document& doc, const Uuid& owner, const std::optional<Uuid>& target,
                                            double frame, std::string_view socket, std::string& error) {
  const auto* board = doc.owning_artboard(owner);
  const double fps = board ? board->timeline.fps : doc.timeline().fps;
  const double seconds = frame / fps;
  if (socket == "fps") return GraphValue{fps};
  if (socket == "record_tc") return GraphValue{graph_timecode(seconds + (board && board->editorial ? board->editorial->origin.seconds() : 0.), fps)};
  // The explicit clip, or the topmost video active now on the owner's artboard.
  const ImageIntent* clip{};
  if (target) {
    clip = doc.raster.find_image(*target);
    if (!clip || !clip->video) { error = "Clip Timing target is not a video clip."; return {}; }
  } else {
    for (const auto& image : doc.raster.images())
      if (image.video && doc.owning_artboard(image.id) == board && video_source_time(doc, image, seconds)) clip = &image;
  }
  const bool active = clip && video_source_time(doc, *clip, seconds).has_value();
  const auto length = clip ? std::llround((video_clip_end(doc, *clip) - clip->video->start_seconds) * fps) : 0;
  const auto in_shot = active ? std::llround(std::floor((seconds - clip->video->start_seconds) * fps + 1e-9)) : 0;
  if (socket == "clip_name") return GraphValue{active ? clip->name : std::string{}};
  if (socket == "clip_frame") return GraphValue{static_cast<std::int64_t>(in_shot)};
  if (socket == "clip_length") return GraphValue{static_cast<std::int64_t>(active ? length : 0)};
  if (socket == "frames_remaining") return GraphValue{static_cast<std::int64_t>(active ? std::max<long long>(0, length - in_shot) : 0)};
  if (socket == "source_tc") {
    if (!active) return GraphValue{std::string{}};
    const auto& video = *clip->video;
    const double media_origin = video.editorial ? video.editorial->origin.seconds() : 0.;
    const double rate = video.frames_per_second > 0 ? video.frames_per_second : fps;
    return GraphValue{graph_timecode(*video_source_time(doc, *clip, seconds) + media_origin, rate)};
  }
  error = "Clip Timing output socket is unavailable.";
  return {};
}
} // namespace vecto::core
