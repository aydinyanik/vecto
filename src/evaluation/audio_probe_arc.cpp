#include "vecto/core/audio_probe.hpp"
#include "audio_probe_curve.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace vecto::core {
namespace {
double display_arc(double arc, bool closed) { return closed ? arc - std::floor(arc) : std::clamp(arc, 0., 1.); }
Point unit_normal(const geometry::ArcLengthTable& table, const geometry::PathCoordinate& at) {
  const auto tangent = geometry::path_tangent_at(table, at);
  const auto length = std::hypot(tangent.x, tangent.y);
  return length > 1e-12 ? Point{-tangent.y / length, tangent.x / length} : Point{0, 1};
}
double inverse_arc(const geometry::ArcLengthTable& table, std::size_t index, double parameter) {
  const auto& contour = table.contours.front();
  const auto& segment = contour.segments[index];
  if (segment.kind == geometry::ArcLengthSegmentKind::line || parameter <= 0. || parameter >= 1.)
    return geometry::normalized_length_at_parameter(table, 0, index, parameter);
  // The generic parameter-to-length helper linearly interpolates within leaves;
  // the forward editor query integrates cubic speed there. Invert that exact
  // mapping with a fixed budget, avoiding handle jumps between the two queries.
  auto low = segment.cumulative / contour.length;
  auto high = (segment.cumulative + segment.length) / contour.length;
  for (int iteration = 0; iteration < 40; ++iteration) {
    const auto middle = std::midpoint(low, high);
    const auto at = geometry::path_coordinate_at(table, 0, middle);
    if (at.segment < index || (at.segment == index && at.parameter < parameter)) low = middle;
    else high = middle;
  }
  return std::midpoint(low, high);
}
}
struct AudioProbeArcCache::Impl final {
  std::unique_ptr<Document> document;
  AudioProbeSelection selection;
  double frame{};
  geometry::ArcLengthTable table;
  AudioProbeHandleArcs handles;
  void prepare(const Document& d, const AudioProbeSelection& ref, double at) {
    if (document && selection == ref && frame == at && *document == d) return;
    document.reset(); table = {}; handles = {};
    const auto* image = d.raster.find_image(ref.owner);
    const auto* board = d.owning_artboard(ref.owner);
    if (!image || !image->video || !board || !std::isfinite(at)) {
      handles.diagnostic = "Audio FX clip is unavailable"; return;
    }
    try {
      AudioProbeSampler sampler(d, ref.owner, {}, image->video->start_seconds, video_clip_end(d, *image), board->timeline.fps);
      const auto* curve = sampler.curve(ref.probe, at);
      if (!curve || !curve->valid) {
        handles.diagnostic = curve ? curve->diagnostic : "Audio FX Curve Probe is unavailable"; return;
      }
      table = curve->curve;
      const auto sampled = sampled_document_at_frame(d, at, d.mutation_revision(), {});
      const auto* probe = audio_probe(sampled.document(), ref);
      if (!probe) { handles.diagnostic = "Audio FX Curve Probe is unavailable"; return; }
      handles = {true, table.contours.front().closed, probe->start + probe->offset,
          probe->end + probe->offset, probe->offset, {}};
      document = std::make_unique<Document>(d); selection = ref; frame = at;
    } catch (const std::runtime_error& error) { handles.diagnostic = error.what(); }
  }
  AudioProbeArcPoint point(double arc) const {
    AudioProbeArcPoint result;
    result.closed = handles.closed; result.diagnostic = handles.diagnostic;
    if (!handles.valid) return result;
    if (!std::isfinite(arc)) { result.diagnostic = "Audio probe arc must be finite"; return result; }
    result.valid = true; result.normalized_arc = display_arc(arc, result.closed);
    const auto at = geometry::path_coordinate_at(table, 0, result.normalized_arc);
    result.position = at.point; result.normal = unit_normal(table, at);
    return result;
  }
};
AudioProbeArcCache::AudioProbeArcCache() : impl_(std::make_unique<Impl>()) {}
AudioProbeArcCache::~AudioProbeArcCache() = default;
AudioProbeArcPoint AudioProbeArcCache::point(const Document& d, const AudioProbeSelection& ref, double frame, double arc) {
  impl_->prepare(d, ref, frame); return impl_->point(arc);
}
AudioProbeHandleArcs AudioProbeArcCache::handles(const Document& d, const AudioProbeSelection& ref, double frame) {
  impl_->prepare(d, ref, frame); return impl_->handles;
}
AudioProbeNearestArc AudioProbeArcCache::nearest(const Document& d, const AudioProbeSelection& ref,
    double frame, Point world, std::optional<double> previous) {
  impl_->prepare(d, ref, frame);
  AudioProbeNearestArc result;
  result.closed = impl_->handles.closed; result.diagnostic = impl_->handles.diagnostic;
  if (!impl_->handles.valid) return result;
  if (!std::isfinite(world.x) || !std::isfinite(world.y) || (previous && !std::isfinite(*previous))) {
    result.diagnostic = "Audio probe nearest query must be finite"; return result;
  }
  // Reuse the existing editable-curve closest-point solver on each evaluated
  // world segment. This temporary query shape carries no document identities.
  PathIntent path;
  path.contours.resize(1);
  auto& contour = path.contours.front();
  contour.anchors.resize(2); contour.segments.resize(1);
  auto best = std::numeric_limits<double>::infinity();
  const auto& segments = impl_->table.contours.front().segments;
  for (std::size_t i = 0; i < segments.size(); ++i) {
    const auto& segment = segments[i];
    auto& a = contour.anchors[0]; auto& b = contour.anchors[1];
    a.position = segment.cubic[0]; b.position = segment.cubic[3];
    a.outgoing.reset(); b.incoming.reset();
    if (segment.kind == geometry::ArcLengthSegmentKind::cubic) {
      a.outgoing = Point{segment.cubic[1].x - a.position.x, segment.cubic[1].y - a.position.y};
      b.incoming = Point{segment.cubic[2].x - b.position.x, segment.cubic[2].y - b.position.y};
    }
    const auto at = nearest_path_segment(path, world);
    if (!at || at->squared_distance >= best) continue;
    best = at->squared_distance;
    const auto arc = inverse_arc(impl_->table, i, at->parameter);
    const auto point = impl_->point(arc);
    result.valid = point.valid; result.position = at->point; result.normal = point.normal;
    result.normalized_arc = point.normalized_arc; result.distance = std::sqrt(best);
  }
  if (result.valid && result.closed && previous)
    result.normalized_arc += std::round(*previous - result.normalized_arc);
  return result;
}
AudioProbeArcPoint audio_probe_arc_point(const Document& d, const AudioProbeSelection& ref, double frame, double arc) {
  return AudioProbeArcCache{}.point(d, ref, frame, arc);
}
AudioProbeNearestArc audio_probe_nearest_arc(const Document& d, const AudioProbeSelection& ref,
    double frame, Point world, std::optional<double> previous) {
  return AudioProbeArcCache{}.nearest(d, ref, frame, world, previous);
}
AudioProbeHandleArcs audio_probe_handle_arcs(const Document& d, const AudioProbeSelection& ref, double frame) {
  return AudioProbeArcCache{}.handles(d, ref, frame);
}
}
