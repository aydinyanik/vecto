#include "skia_working_color.hpp"
#include "skia_float_mesh.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_blend_mode.hpp"
#include "skia_adapter_conversions.hpp"

#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"

#include "include/core/SkBlendMode.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkShader.h"
#include "include/core/SkVertices.h"
#include "include/effects/SkDashPathEffect.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <limits>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {

std::size_t interval_count(core::EvaluationQuality quality,
                           const geometry::ArcLengthContour& contour) noexcept {
  const std::size_t quality_minimum = quality == core::EvaluationQuality::interactive
      ? 64U : quality == core::EvaluationQuality::preview ? 192U : 384U;
  // Color subdivision depends on normalized path coordinate and stop shading,
  // not on Ganesh's geometry tessellation density.
  return std::clamp(std::max(quality_minimum, contour.segments.size() * 2U),
                    quality_minimum, std::size_t{1024});
}

SkPath build_variable_width_outline(
    const core::EvaluatedAppearanceEntry& entry,
    const geometry::ArcLengthTable& table, double device_scale) {
  SkPathBuilder result;
  result.setFillType(SkPathFillType::kWinding);
  const auto coverage=entry.brush_coverage && entry.brush_coverage->marks.size()==1
      ? entry.brush_coverage->marks.front().contours : geometry::variable_width_stroke_coverage(entry,table,device_scale);
  for (const auto& contour : coverage) {
    if (contour.empty()) continue;
    result.moveTo(static_cast<float>(contour.front().x), static_cast<float>(contour.front().y));
    for (std::size_t index = 1; index < contour.size(); ++index)
      result.lineTo(static_cast<float>(contour[index].x), static_cast<float>(contour[index].y));
    result.close();
  }
  return result.detach();
}

// Pressure-only Pencil strokes share immutable arc-length tables across redraws
// and unchanged sampled Trim output. Retain the expanded SkPath, not source intent.
struct StrokeOutlineResource final {
  std::weak_ptr<const geometry::ArcLengthTable> table;
  double width{}, pressure_influence{}, dash_offset{}, device_scale{};
  core::StrokeCap cap{};
  bool fit_endpoints{};
  core::StrokeJoin join{};
  double miter_limit{};
  std::vector<core::StrokeWidthKnot> width_profile;
  std::vector<std::shared_ptr<const geometry::StrokeWidthModulation>> width_modulations;
  std::vector<core::PathPressureKnot> pressure_profile;
  std::vector<double> dashes;
  SkPath path;
  std::size_t bytes{};
  const geometry::ArcLengthTable* key{}; // Index identity; matches() still checks liveness.

  bool matches(const core::EvaluatedAppearanceEntry& entry, double scale) const {
    // These are the inputs read by ordinary variable-width expansion. Color,
    // opacity and alignment clipping are applied after the cached outline.
    return table.lock() == entry.path_length_table && device_scale == scale &&
        width == entry.stroke_width && pressure_influence == entry.stroke_pressure_influence &&
        dash_offset == entry.dash_offset && cap == entry.stroke_cap &&
        fit_endpoints == entry.stroke_fit_endpoints &&
        join == entry.stroke_join && miter_limit == entry.miter_limit &&
        width_profile == entry.stroke_width_profile &&
        width_modulations == entry.stroke_width_modulations &&
        pressure_profile == entry.source_pressure_profile && dashes == entry.dash_pattern;
  }
};

struct StrokeOutlineCache final {
  using Entries = std::list<StrokeOutlineResource>;
  Entries entries; // Most recently used first.
  std::unordered_multimap<const geometry::ArcLengthTable*, Entries::iterator> index;
  std::size_t bytes{};

  void erase(Entries::iterator it) {
    auto [first, last] = index.equal_range(it->key);
    for (; first != last; ++first)
      if (first->second == it) { index.erase(first); break; }
    bytes -= it->bytes;
    entries.erase(it);
  }
};
StrokeOutlineCache& stroke_outline_cache() { return render_caches().get<StrokeOutlineCache>(); }

SkPath variable_width_outline(const core::EvaluatedAppearanceEntry& entry,
                             double device_scale, SceneDrawMetrics& metrics) {
  if (entry.brush_family != core::BrushFamily::none)
    return build_variable_width_outline(entry, *entry.path_length_table, device_scale);
  auto& cache = stroke_outline_cache();
  const auto* key = entry.path_length_table.get();
  for (auto [slot, last] = cache.index.equal_range(key); slot != last; ++slot) {
    const auto it = slot->second;
    if (!it->matches(entry, device_scale)) continue;
    cache.entries.splice(cache.entries.begin(), cache.entries, it);
    ++metrics.stroke_outline_cache_hits;
    metrics.stroke_outline_cache_bytes = cache.bytes;
    return cache.entries.front().path;
  }
  // On a miss, drop outlines whose arc-length tables have been released.
  for (auto it = cache.entries.begin(); it != cache.entries.end();) {
    const auto next = std::next(it);
    if (it->table.expired()) cache.erase(it);
    it = next;
  }
  auto path = build_variable_width_outline(entry, *entry.path_length_table, device_scale);
  ++metrics.stroke_outline_builds;
  StrokeOutlineResource resource{entry.path_length_table, entry.stroke_width,
      entry.stroke_pressure_influence, entry.dash_offset, device_scale, entry.stroke_cap,
      entry.stroke_fit_endpoints, entry.stroke_join, entry.miter_limit,
      entry.stroke_width_profile, entry.stroke_width_modulations,
      entry.source_pressure_profile, entry.dash_pattern, path};
  resource.key = key;
  resource.bytes = sizeof(resource) + path.approximateBytesUsed() +
      resource.width_profile.capacity() * sizeof(core::StrokeWidthKnot) +
      resource.pressure_profile.capacity() * sizeof(core::PathPressureKnot) +
      resource.dashes.capacity() * sizeof(double);
  for (const auto& knot : resource.width_profile) resource.bytes += knot.id.text().capacity() + 1U;
  resource.bytes += resource.width_modulations.capacity() * sizeof(resource.width_modulations.front());
  for (const auto& modulation : resource.width_modulations) {
    resource.bytes += sizeof(*modulation) + modulation->contours.capacity() * sizeof(modulation->contours.front());
    for (const auto& contour : modulation->contours)
      resource.bytes += contour.capacity() * sizeof(geometry::WidthProfilePoint);
  }
  constexpr std::size_t budget = 8U * 1024U * 1024U;
  if (resource.bytes <= budget) {
    cache.bytes += resource.bytes;
    cache.entries.push_front(std::move(resource));
    cache.index.emplace(key, cache.entries.begin());
    // Hashed lookup keeps hits O(1), so the entry cap only bounds bookkeeping.
    while (cache.bytes > budget || cache.entries.size() > 1024U)
      cache.erase(std::prev(cache.entries.end()));
  }
  metrics.stroke_outline_cache_bytes = cache.bytes;
  return path;
}

// Along-curve gradient colors: sampling the ramp (color-space conversion per vertex)
// dominated these draws. The mesh asks for colors in a sequence fixed by the inputs
// below, so a draw records (coordinate, color) pairs and a later draw with the same
// inputs replays them, comparing each coordinate; any difference computes instead.
// The interval count and coverage guard depend on the device scale, so it is exact.
// One entry per arc-length table. A first draw with new inputs keeps only the inputs
// and the second records, so a zoom (new scale every frame) never pays for recording.
struct PathGradientColorResource final {
  std::weak_ptr<const geometry::ArcLengthTable> table;
  core::PathLengthMaterialIntent material;
  double opacity{}, device_scale{}, half_width{}, miter_limit{};
  core::StrokeJoin join{};
  bool recorded{};
  std::vector<double> coordinates;
  std::vector<SkColor4f> colors;
  std::size_t bytes{};
  const geometry::ArcLengthTable* key{};

  bool matches(const core::EvaluatedAppearanceEntry& entry, double opacity_value,
               double scale, double half) const {
    return table.lock() == entry.path_length_table && opacity == opacity_value &&
        device_scale == scale && half_width == half && join == entry.stroke_join &&
        miter_limit == entry.miter_limit && material == *entry.path_length_material;
  }
};

struct PathGradientColorCache final {
  using Entries = std::list<PathGradientColorResource>;
  Entries entries; // Most recently used first.
  std::unordered_map<const geometry::ArcLengthTable*, Entries::iterator> index;
  std::size_t bytes{};

  void erase(Entries::iterator it) {
    index.erase(it->key);
    bytes -= it->bytes;
    entries.erase(it);
  }

  void trim() {
    constexpr std::size_t budget = 32U * 1024U * 1024U;
    while (!entries.empty() && (bytes > budget || entries.size() > 4096U)) erase(std::prev(entries.end()));
  }

  // The entry for these inputs: recorded (replay it), unrecorded (record into it), or
  // null after storing the inputs of a first draw.
  PathGradientColorResource* find(const core::EvaluatedAppearanceEntry& entry, double opacity,
                                  double device_scale, double half_width) {
    const auto* key = entry.path_length_table.get();
    if (const auto slot = index.find(key); slot != index.end()) {
      const auto it = slot->second;
      entries.splice(entries.begin(), entries, it);
      if (it->matches(entry, opacity, device_scale, half_width)) return &*it;
      erase(it);
    }
    PathGradientColorResource resource{entry.path_length_table, *entry.path_length_material, opacity,
        device_scale, half_width, entry.miter_limit, entry.stroke_join, false, {}, {}, 0, key};
    resource.bytes = sizeof(resource) + resource.material.stops.capacity() * sizeof(core::GradientStop);
    bytes += resource.bytes;
    entries.push_front(std::move(resource));
    index.emplace(key, entries.begin());
    trim();
    return nullptr;
  }

  void record(PathGradientColorResource& resource, std::vector<double>&& coordinates,
              std::vector<SkColor4f>&& colors) {
    coordinates.shrink_to_fit();
    colors.shrink_to_fit();
    const auto extra = coordinates.capacity() * sizeof(double) + colors.capacity() * sizeof(SkColor4f);
    resource.coordinates = std::move(coordinates);
    resource.colors = std::move(colors);
    resource.recorded = true;
    resource.bytes += extra;
    bytes += extra;
    trim();
  }
};
PathGradientColorCache& path_gradient_color_cache() { return render_caches().get<PathGradientColorCache>(); }

}  // namespace

void clear_stroke_outline_cache() noexcept { stroke_outline_cache() = {}; }

bool draw_path_length_stroke(
    SkCanvas& canvas, const core::DrawItem& item,
    const core::EvaluatedAppearanceEntry& entry,
    SceneDrawMetrics& metrics) {
#include "skia_perspective_stroke.inc"
  const bool continuous_brush=geometry::uses_continuous_brush(entry);
  const bool curve_gradient=entry.path_length_material && entry.path_length_material->mode==core::PathGradientMode::along_curve;
  if (entry.brush_family != core::BrushFamily::none && !(continuous_brush && curve_gradient) && draw_brush(canvas, item, entry, metrics)) return true;
  const bool variable_width = geometry::uses_variable_width_stroke(entry);
  const auto device = canvas.getLocalToDeviceAs3x3();
  const double device_scale = std::max<double>({1.0e-6,
      std::hypot(device.getScaleX(), device.getSkewY()),
      std::hypot(device.getSkewX(), device.getScaleY())});
  SkPath variable_outline;
  if (variable_width && entry.path_length_table)
    variable_outline = variable_width_outline(entry, device_scale, metrics);
  // Zero pressure has no coverage; do not fall back to a full-width Stroke.
  if (variable_width && entry.path_length_table && variable_outline.isEmpty()) return true;
  if (variable_width && !variable_outline.isEmpty() &&
      (!entry.path_length_material ||
       entry.path_length_material->mode != core::PathGradientMode::along_curve)) {
    SkPaint variable_paint;
    variable_paint.setAntiAlias(artwork_antialias());
    variable_paint.setStyle(SkPaint::kFill_Style);
    apply_material_paint(entry, item, canvas, variable_paint,
                         entry.path_length_table->quality, metrics);
    apply_blend_mode(variable_paint, entry.blend_mode);
    variable_paint.setAlphaf(static_cast<float>(
        entry.opacity * (item.stale ? 0.55 : 1.0)));
    const auto full_path = item.path ? cached_sk_path(item.path, metrics) : SkPath{};
    const bool aligned = item.path &&
        entry.stroke_alignment != core::StrokeAlignment::center;
    if (aligned) {
      canvas.save();
      canvas.clipPath(full_path,
          entry.stroke_alignment == core::StrokeAlignment::inside
              ? SkClipOp::kIntersect : SkClipOp::kDifference, artwork_antialias());
    }
    canvas.drawPath(variable_outline, variable_paint);
    if (aligned) canvas.restore();
    ++metrics.draw_calls;
    return true;
  }
  if (!entry.path_length_material) return false;
  const auto& material = *entry.path_length_material;
  if (material.kind == core::PathLengthMaterialKind::unknown) return true;
  if (material.mode != core::PathGradientMode::along_curve) return false;
  if (!entry.path_length_table || entry.path_length_table->contours.empty() ||
      material.stops.empty()) return true;

  SkPaint paint;
  paint.setAntiAlias(artwork_antialias());
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(static_cast<SkScalar>(entry.stroke_width *
      (entry.stroke_alignment == core::StrokeAlignment::center ? 1.0 : 2.0)));
  paint.setStrokeCap(sk_stroke_cap(entry.stroke_cap));
  paint.setStrokeJoin(sk_stroke_join(entry.stroke_join));
  paint.setStrokeMiter(static_cast<SkScalar>(entry.miter_limit));

  const auto full_path = item.path ? cached_sk_path(item.path, metrics) : SkPath{};
  const bool total_zero = std::ranges::all_of(
      entry.path_length_table->contours,
      [](const geometry::ArcLengthContour& contour) { return contour.length <= 0.0; });
  if (total_zero) {
    const auto linear = geometry::sample_path_gradient(material, 0.0);
    set_working_color(paint, geometry::to_document_color(linear));
    paint.setAlphaf(static_cast<float>(std::clamp(
        entry.opacity * (item.stale ? 0.55 : 1.0), 0.0, 1.0)));
    paint.setStrokeCap(sk_stroke_cap(entry.stroke_cap));
    canvas.drawPath(full_path, paint);
    ++metrics.draw_calls;
    return true;
  }
  if (!entry.dash_pattern.empty()) {
    std::vector<SkScalar> dash;
    dash.reserve(entry.dash_pattern.size() * 2U);
    for (const auto part : entry.dash_pattern)
      dash.push_back(static_cast<SkScalar>(part));
    if ((dash.size() & 1U) != 0U) {
      const std::size_t count = dash.size();
      for (std::size_t index = 0; index < count; ++index) {
        const auto value = dash[index];
        dash.push_back(value);
      }
    }
    paint.setPathEffect(SkDashPathEffect::Make(
        SkSpan<const SkScalar>(dash.data(), dash.size()),
        static_cast<SkScalar>(entry.dash_offset)));
  }
  const auto stroke_outline = variable_width && !variable_outline.isEmpty()
      ? variable_outline : skpathutils::FillPathWithPaint(full_path, paint);
  const bool aligned = item.path &&
      entry.stroke_alignment != core::StrokeAlignment::center;
  if (aligned) {
    canvas.save();
    canvas.clipPath(full_path,
        entry.stroke_alignment == core::StrokeAlignment::inside
            ? SkClipOp::kIntersect : SkClipOp::kDifference, artwork_antialias());
  }

  canvas.save();
  canvas.clipPath(stroke_outline, artwork_antialias());
  // Draw one replacement-blended color layer inside Skia's exact expanded
  // Stroke clip. There is no persistent white mask and coverage geometry can
  // neither escape the outline nor accumulate alpha at overlaps.
  double half_width = paint.getStrokeWidth() * 0.5;
  if(continuous_brush && !entry.brush_scale_with_object) if(const auto inverse=core::inverse(item.world_matrix))
    half_width*=std::hypot(std::hypot(inverse->a,inverse->b),std::hypot(inverse->c,inverse->d));
  SkRect layer_bounds = full_path.getBounds();
  const float layer_outset = static_cast<float>(half_width *
      std::max(1.0, entry.miter_limit) + 2.0 / device_scale);
  layer_bounds.outset(layer_outset, layer_outset);
  if(entry.brush_coverage) layer_bounds.join(variable_outline.getBounds());
  SkPaint composite_paint;
  apply_blend_mode(composite_paint, entry.blend_mode);
  canvas.saveLayer(&layer_bounds, &composite_paint);
  const double opacity = std::clamp(
      entry.opacity * (item.stale ? 0.55 : 1.0), 0.0, 1.0);
  const auto stop_coordinates = geometry::path_gradient_stop_coordinates(material);
  auto& color_cache = path_gradient_color_cache();
  auto* retained = color_cache.find(entry, opacity, device_scale, half_width);
  const auto* replay = retained && retained->recorded ? retained : nullptr;
  auto* record = retained && !retained->recorded ? retained : nullptr;
  std::size_t replayed = 0;
  std::vector<double> recorded_coordinates;
  std::vector<SkColor4f> recorded_colors;
  std::optional<geometry::PreparedPathGradient> prepared;
  const auto vertex_color = [&](double u) {
    if (replay) {
      if (replayed < replay->coordinates.size() && replay->coordinates[replayed] == u)
        return replay->colors[replayed++];
      replayed = std::numeric_limits<std::size_t>::max();  // Diverged: compute the rest.
    }
    if (!prepared) prepared = geometry::prepare_path_gradient(material);
    auto color = geometry::to_document_color(
        geometry::sample_path_gradient(*prepared, u));
    color.alpha *= opacity;
    const auto result = sk_color(color);
    if (record) {
      recorded_coordinates.push_back(u);
      recorded_colors.push_back(result);
    }
    return result;
  };

  for (std::size_t contour_index = 0;
       contour_index < entry.path_length_table->contours.size(); ++contour_index) {
    const auto& contour = entry.path_length_table->contours[contour_index];
    if (contour.length <= 0.0) continue;
    const double requested = std::ceil(contour.length * device_scale / 1.5);
    const std::size_t raster_intervals = std::isfinite(requested)
        ? static_cast<std::size_t>(std::clamp(requested, 64.0, 4096.0))
        : std::size_t{4096};
    const std::size_t intervals = std::max(
        interval_count(entry.path_length_table->quality, contour), raster_intervals);
    std::vector<double> coordinates;
    coordinates.reserve(intervals + contour.segments.size() + stop_coordinates.size() + 1U);
    for (std::size_t index = 0; index <= intervals; ++index)
      coordinates.push_back(static_cast<double>(index) / intervals);
    for (const auto& segment : contour.segments)
      coordinates.push_back((segment.cumulative + segment.length) / contour.length);
    coordinates.insert(coordinates.end(), stop_coordinates.begin(), stop_coordinates.end());
    std::ranges::sort(coordinates);
    auto unique_end = std::unique(coordinates.begin(), coordinates.end(),
        [](double left, double right) { return std::abs(left - right) <= 1.0e-10; });
    coordinates.erase(unique_end, coordinates.end());
    if (coordinates.size() < 2U) continue;
    std::vector<core::Point> centers;
    centers.reserve(coordinates.size());
    for (const double u : coordinates)
      centers.push_back(geometry::path_coordinate_at(
          *entry.path_length_table, contour_index, u).point);

#include "skia_path_gradient_mesh.inc"
    SkPaint mesh_paint;
    mesh_paint.setBlendMode(SkBlendMode::kSrc);
    if (draw_float_triangles(canvas, vertices, colors, mesh_paint)) {
      ++metrics.draw_calls;
      if (!seam_overlay_vertices.empty() &&
          draw_float_triangles(canvas, seam_overlay_vertices, seam_overlay_colors, mesh_paint))
        ++metrics.draw_calls;
      metrics.path_gradient_intervals += coordinates.size() - 1U;
    }
  }

  if (record) color_cache.record(*record, std::move(recorded_coordinates), std::move(recorded_colors));

  canvas.restore();  // composite the color layer into the scene
  canvas.restore();  // release the exact Stroke clip
  if (aligned) canvas.restore();
  return true;
}

}  // namespace vecto::renderer::detail
#include "vecto/core/document_algorithms.hpp"
