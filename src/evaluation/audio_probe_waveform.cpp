#include "vecto/core/audio_probe.hpp"
#include "audio_probe_curve.hpp"
#include "audio_probe_sampler.hpp"
#include "audio_waveform_levels.hpp"
#include "vecto/core/audio_stream.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
void append(std::string& text, std::string_view message) {
  if (!text.empty()) text += "; ";
  text += message;
}
Point normal(const geometry::ArcLengthTable& table, const geometry::PathCoordinate& at) {
  const auto tangent = geometry::path_tangent_at(table, at);
  const auto length = std::hypot(tangent.x, tangent.y);
  return length > 1e-12 ? Point{-tangent.y / length, tangent.x / length} : Point{0, 1};
}
struct Column final { double phase{}, first{}, last{}, seconds{}; bool starts{}; };
AudioProbeWaveform query(const Document& d, const AudioProbeSelection& selection, double frame,
    double spacing, std::size_t cap, std::stop_token stop) {
  AudioProbeWaveform result;
  const auto* image = d.raster.find_image(selection.owner);
  const auto* board = d.owning_artboard(selection.owner);
  if (!image || !image->video || !board || !std::isfinite(frame)) {
    result.diagnostic = "Audio FX clip is unavailable"; return result;
  }
  if (!std::isfinite(spacing) || spacing <= 0.) {
    result.diagnostic = "Audio waveform spacing must be positive and finite"; return result;
  }
  const auto start = image->video->start_seconds, end = video_clip_end(d, *image), fps = board->timeline.fps;
  if (!(end > start) || !(fps > 0.) || !std::isfinite(end)) {
    result.diagnostic = "Audio FX clip has no usable presentation span"; return result;
  }
  const auto sampled = sampled_document_at_frame(d, frame, d.mutation_revision(), {});
  const auto* probe = audio_probe(sampled.document(), selection);
  if (!probe) { result.diagnostic = "Audio FX Curve Probe is unavailable"; return result; }
  AudioProbeSampler mapping(d, selection.owner, {}, start, end, fps);
  const auto* path = mapping.curve(selection.probe, frame);
  if (!path || !path->valid) {
    result.diagnostic = path ? path->diagnostic : "Audio FX probe curve is unavailable"; return result;
  }
  const auto& table = path->curve;
  result.closed = table.contours.front().closed;
  if (result.closed) {
    const auto seam = geometry::path_coordinate_at(table, 0, 0.);
    result.seam = seam.point; result.seam_normal = normal(table, seam);
  }
  const bool tempo = probe->timing == AudioProbeTiming::tempo && std::isfinite(path->beats(start, probe->laps_per));
  if (!tempo && probe->timing == AudioProbeTiming::tempo)
    append(result.diagnostic, "Audio FX beat data unavailable; using Clip Span timing");
  const auto laps = std::clamp(probe->laps, kAudioProbeMinLaps, kAudioProbeMaxLaps);
  const double first_phase = tempo ? path->beats(start, probe->laps_per) * laps : 0.;
  const double last_phase = tempo ? path->beats(end, probe->laps_per) * laps : laps;
  if (!std::isfinite(first_phase) || !std::isfinite(last_phase) || !(last_phase > first_phase)) {
    result.diagnostic = "Audio FX probe timing has no usable traversal"; return result;
  }
  const auto time = [&](double phase) {
    return std::clamp(tempo ? path->seconds(phase / laps, probe->laps_per) :
        start + phase / laps * (end - start), start, end);
  };
  const auto arc = [&](double phase) {
    if (probe->direction == AudioProbeDirection::reverse) phase = 1. - phase;
    return std::lerp(probe->start, probe->end, phase) + probe->offset;
  };
  result.capped = cap > kAudioWaveformSampleLimit;
  cap = std::min(cap, kAudioWaveformSampleLimit);
  if (!cap) return result;
  struct Run { double lap{}, a{}, b{}, wanted{}; };
  std::vector<Run> runs;
  const auto run_count = std::ceil(last_phase) - std::floor(first_phase);
  const auto kept = std::size_t(std::min(double(cap), run_count));
  result.capped = result.capped || double(kept) < run_count;
  double total{};
  for (std::size_t i = 0; i < kept; ++i) {
    const auto lap = std::floor(first_phase) + std::floor((double(i) + .5) * run_count / double(kept));
    const auto a = std::max(first_phase, lap), b = std::min(last_phase, lap + 1.);
    const auto ua = arc(a - lap), ub = arc(b - lap);
    const auto distance = table.contours.front().length * (result.closed ? std::abs(ub - ua) :
        std::abs(std::clamp(ub, 0., 1.) - std::clamp(ua, 0., 1.)));
    const auto wanted = std::max(1., std::ceil(distance / spacing));
    runs.push_back({lap, a, b, std::min(wanted, double(cap))});
    total += runs.back().wanted;
    result.capped = result.capped || wanted > double(cap);
  }
  result.capped = result.capped || total > double(cap);
  std::vector<Column> columns;
  columns.reserve(std::min(cap, std::size_t(total)));
  double consumed{};
  std::size_t allocated{};
  for (const auto& run : runs) {
    consumed += run.wanted - 1.;
    const auto extras = total <= double(cap) ? std::size_t(consumed) :
        std::size_t(std::round(consumed / (total - double(kept)) * double(cap - kept)));
    const auto count = 1 + extras - allocated;
    allocated = extras;
    const auto ua = arc(run.a - run.lap), ub = arc(run.b - run.lap);
    const auto phase = [&](double fraction) {
      if (!result.closed && std::clamp(ua, 0., 1.) != std::clamp(ub, 0., 1.)) {
        const auto u = std::lerp(std::clamp(ua, 0., 1.), std::clamp(ub, 0., 1.), fraction);
        fraction = (u - ua) / (ub - ua);
      }
      return std::lerp(run.a, run.b, fraction);
    };
    for (std::size_t i = 0; i < count; ++i) {
      // Clamped holds belong to the outer column's time slice, rather than
      // wasting the distance budget on coincident endpoint columns.
      const auto a = i == 0 ? run.a : phase(double(i) / double(count));
      const auto b = i + 1 == count ? run.b : phase(double(i + 1) / double(count));
      const auto middle = phase((double(i) + .5) / double(count));
      columns.push_back({middle - run.lap, time(a), time(b), time(middle), i == 0});
    }
  }
  if (result.capped) append(result.diagnostic, "Audio waveform sample cap reached");
  std::vector<double> times;
  times.reserve(columns.size());
  for (const auto& column : columns) times.push_back(column.seconds);
  AudioWaveformLevels levels(d, *image, start, end, fps, times, stop);
  result.peaks_pending = levels.pending();
  if (result.peaks_pending) append(result.diagnostic, "Audio waveform peaks pending");
  result.samples.reserve(columns.size());
  for (std::size_t i = 0; i < columns.size(); ++i) {
    if (stop.stop_requested()) return {{}, {}, {}, {}, false, false, false, "Audio waveform query cancelled"};
    const auto& column = columns[i];
    auto u = arc(column.phase);
    u = result.closed ? u - std::floor(u) : std::clamp(u, 0., 1.);
    const auto coordinate = geometry::path_coordinate_at(table, 0, u);
    const auto level = levels.sample(column.first, column.last, times[i]);
    result.samples.push_back({coordinate.point, normal(table, coordinate), times[i] - start,
        level.minimum, level.maximum, column.starts, level.clips});
  }
  const auto playhead = frame / fps - start;
  if (playhead >= 0. && playhead < end - start && !result.samples.empty()) {
    const auto at = std::ranges::min_element(result.samples, {}, [&](const auto& sample) {
      return std::abs(sample.clip_seconds - playhead);
    });
    result.playhead = std::size_t(at - result.samples.begin());
  }
  return result;
}
}
AudioProbeWaveform audio_probe_waveform(const Document& d, const AudioProbeSelection& selection,
    double frame, double spacing, std::size_t cap, std::stop_token stop) {
  if (stop.stop_requested()) { AudioProbeWaveform result; result.diagnostic = "Audio waveform query cancelled"; return result; }
  try {
    return query(d, selection, frame, spacing, cap, stop);
  } catch (const std::runtime_error& error) {
    AudioProbeWaveform result;
    result.diagnostic = stop.stop_requested() ? "Audio waveform query cancelled" : error.what();
    return result;
  }
}
struct AudioProbeWaveformCache::Impl final {
  std::unique_ptr<Document> document;
  AudioProbeSelection selection;
  double frame{}, spacing{};
  std::size_t cap{};
  std::shared_ptr<const SoundAudioData> peaks;
  AudioProbeWaveform result;
};
AudioProbeWaveformCache::AudioProbeWaveformCache() : impl_(std::make_unique<Impl>()) {}
AudioProbeWaveformCache::~AudioProbeWaveformCache() = default;
const AudioProbeWaveform& AudioProbeWaveformCache::query(const Document& d, const AudioProbeSelection& selection,
    double frame, double spacing, std::size_t cap, std::stop_token stop) {
  const auto* image = d.raster.find_image(selection.owner);
  const auto data = image ? image->audio_source : nullptr;
  const auto published = data && data->stream ? data->stream->peaks() : data;
  auto& cache = *impl_;
  if (stop.stop_requested()) {
    cache.document.reset(); cache.result = audio_probe_waveform(d, selection, frame, spacing, cap, stop); return cache.result;
  }
  if (cache.document && cache.frame == frame && cache.spacing == spacing && cache.cap == cap &&
      cache.selection == selection && cache.peaks == published && *cache.document == d) return cache.result;
  cache.result = audio_probe_waveform(d, selection, frame, spacing, cap, stop);
  cache.document = stop.stop_requested() ? nullptr : std::make_unique<Document>(d);
  cache.selection = selection; cache.frame = frame; cache.spacing = spacing; cache.cap = cap; cache.peaks = published;
  return cache.result;
}
}
