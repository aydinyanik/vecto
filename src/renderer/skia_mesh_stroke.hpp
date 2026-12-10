#pragma once

#include "skia_scene_draw_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkBlender.h"
#include "include/core/SkPathEffect.h"
#include "include/core/SkShader.h"
#include "include/core/SkPathUtils.h"
#include "include/pathops/SkPathOps.h"
#include <algorithm>
#include <array>
#include <iterator>
#include <list>
#include <map>
#include <optional>
#include <vector>

namespace vecto::renderer::detail {

struct MeshStrokeCache final {
  static constexpr std::size_t kMaxEntries = 64;
  static constexpr std::size_t kMaxBytes = 16 * 1024 * 1024;
  struct Entry {
    std::uint32_t generation{}, topology_generation{};
    SkPathFillType fill_type{};
    core::StrokeAlignment alignment{};
    SkPaint paint;
    SkPath coverage;
    std::size_t bytes{};
  };
  std::list<Entry> entries;
  std::size_t bytes{};
};

inline MeshStrokeCache& mesh_stroke_cache() { return render_caches().get<MeshStrokeCache>(); }

inline void clear_mesh_stroke_cache() noexcept { mesh_stroke_cache() = {}; }

// Mesh interiors have one centered line per shared edge. Only the resolved
// boundary (including holes) uses the authored Inside/Outside alignment.
inline bool draw_mesh_stroke(SkCanvas& canvas, const SkPath& path,
    const SkPaint& paint, core::StrokeAlignment alignment,
    bool independent_contours, SceneDrawMetrics& metrics,
    const SkPath* topology = nullptr) {
  if (!independent_contours) return false;
  SkPaint outline_paint = paint;
  outline_paint.setShader(nullptr);
  outline_paint.setBlender(nullptr);
  outline_paint.setColor(SK_ColorBLACK);
  const auto build_coverage = [&]() -> std::optional<SkPath> {
    // A centered mesh is already a single stroke draw: winding coverage unifies
    // shared edges and junctions without PathOps or repeated alpha blending.
    // This also covers curved/clipped cells and transformed meshes; requiring
    // rectangles sent an entire dense grid through PathOps for one curved edge.
    // Aligned/dashed meshes still need the resolved boundary below.
    if (alignment == core::StrokeAlignment::center && !outline_paint.getPathEffect())
      return skpathutils::FillPathWithPaint(path, outline_paint);
    ++metrics.mesh_stroke_pathops_builds;
    struct Edge {
      SkPath::Verb verb;
      std::array<SkPoint, 4> points{};
      std::array<SkPoint, 2> topology{};
      float weight{};
      std::array<float, 10> key{};
    };
    std::vector<std::vector<Edge>> contours;
    std::map<std::array<float, 10>, unsigned> counts;
    SkPath::Iter iter(path, true);
    SkPath::Iter topology_iter(topology ? *topology : path, true);
    SkPoint points[4];
    SkPoint topology_points[4];
    for (auto verb = iter.next(points); verb != SkPath::kDone_Verb; verb = iter.next(points)) {
      const auto topology_verb = topology_iter.next(topology_points);
      if (verb == SkPath::kMove_Verb) { contours.emplace_back(); continue; }
      if (verb == SkPath::kClose_Verb) continue;
      const int size = verb == SkPath::kLine_Verb ? 2 : verb == SkPath::kCubic_Verb ? 4 : 3;
      Edge edge{verb};
      std::copy_n(points, size, edge.points.begin());
      std::copy_n(topology_verb == verb ? topology_points : points, 2, edge.topology.begin());
      edge.weight = verb == SkPath::kConic_Verb ? iter.conicWeight() : 0.0F;
      edge.key[0] = static_cast<float>(verb);
      edge.key[1] = edge.weight;
      const bool reverse = std::pair{points[0].x(), points[0].y()} >
          std::pair{points[size - 1].x(), points[size - 1].y()};
      for (int i = 0; i < size; ++i) {
        const auto point = points[reverse ? size - i - 1 : i];
        edge.key[2 + i * 2] = point.x(); edge.key[3 + i * 2] = point.y();
      }
      ++counts[edge.key];
      contours.back().push_back(edge);
    }
    // Adaptive rectangular cells meet at T-junctions. Partition collinear grid
    // edges at all neighbor endpoints before matching, so a long side and its
    // several shorter neighbors resolve to the same shared runs. Curves and
    // non-axis-aligned mesh edges retain their exact matching below. Inherited
    // appearance replay supplies the original topology alongside its transformed
    // path; cuts then use the replayed neighbor's actual endpoint, not an estimate.
    using Axis = std::pair<bool, float>; // vertical, fixed coordinate
    std::map<Axis, std::map<float, SkPoint>> cuts;
    const auto axis_of = [](const Edge& edge) -> std::optional<Axis> {
      if (edge.verb != SkPath::kLine_Verb || edge.topology[0] == edge.topology[1]) return {};
      if (edge.topology[0].x() == edge.topology[1].x()) return Axis{true, edge.topology[0].x()};
      if (edge.topology[0].y() == edge.topology[1].y()) return Axis{false, edge.topology[0].y()};
      return {};
    };
    for (const auto& contour : contours) for (const auto& edge : contour)
      if (const auto axis = axis_of(edge)) {
        auto& coordinates = cuts[*axis];
        for (int i = 0; i < 2; ++i)
          coordinates[axis->first ? edge.topology[i].y() : edge.topology[i].x()] = edge.points[i];
      }
    counts.clear();
    for (auto& contour : contours) {
      std::vector<Edge> partitioned;
      for (const auto& edge : contour) {
        const auto axis = axis_of(edge);
        if (!axis) { partitioned.push_back(edge); continue; }
        const auto& coordinates = cuts.at(*axis);
        const float from = axis->first ? edge.topology[0].y() : edge.topology[0].x();
        const float to = axis->first ? edge.topology[1].y() : edge.topology[1].x();
        const auto first = coordinates.lower_bound(std::min(from, to));
        const auto last = coordinates.lower_bound(std::max(from, to));
        const bool forward = from < to;
        for (auto at = forward ? first : last; at != (forward ? last : first);) {
          const auto next = forward ? std::next(at) : std::prev(at);
          Edge part = edge;
          part.points[0] = at->second;
          part.points[1] = next->second;
          const bool reverse = std::pair{part.points[0].x(), part.points[0].y()} >
              std::pair{part.points[1].x(), part.points[1].y()};
          const auto low = part.points[reverse ? 1 : 0], high = part.points[reverse ? 0 : 1];
          part.key[2] = low.x(); part.key[3] = low.y();
          part.key[4] = high.x(); part.key[5] = high.y();
          partitioned.push_back(part);
          at = next;
        }
      }
      contour = std::move(partitioned);
      for (const auto& edge : contour) ++counts[edge.key];
    }
    SkPathBuilder internal;
    for (const auto& contour : contours) {
      const auto boundary = std::ranges::find_if(contour,
          [&](const Edge& edge) { return counts[edge.key] == 1; });
      const auto start = static_cast<std::size_t>(boundary - contour.begin());
      bool connected{};
      // Start after a boundary so shared runs crossing the contour seam keep joins.
      for (std::size_t i = 0; i < contour.size(); ++i) {
        const auto& edge = contour[(start + i + 1) % contour.size()];
        if (counts[edge.key] == 1) { connected = false; continue; }
        if (!connected) internal.moveTo(edge.points[0]);
        switch (edge.verb) {
          case SkPath::kLine_Verb: internal.lineTo(edge.points[1]); break;
          case SkPath::kQuad_Verb: internal.quadTo(edge.points[1], edge.points[2]); break;
          case SkPath::kConic_Verb:
            internal.conicTo(edge.points[1], edge.points[2], edge.weight); break;
          case SkPath::kCubic_Verb:
            internal.cubicTo(edge.points[1], edge.points[2], edge.points[3]); break;
          default: break;
        }
        connected = true;
      }
      if (!contour.empty() && boundary == contour.end()) internal.close();
    }
    const auto boundary = Simplify(path);
    if (!boundary) return {};
    const auto boundary_stroke = skpathutils::FillPathWithPaint(*boundary, outline_paint);
    const auto aligned_boundary = alignment == core::StrokeAlignment::center
        ? std::optional<SkPath>{boundary_stroke} : Op(boundary_stroke, *boundary,
            alignment == core::StrokeAlignment::outside ? kDifference_SkPathOp : kIntersect_SkPathOp);
    if (!aligned_boundary) return {};
    SkPaint centered = outline_paint;
    centered.setStrokeWidth(outline_paint.getStrokeWidth() *
        (alignment == core::StrokeAlignment::center ? 1.0F : 0.5F));
    centered.setStrokeCap(SkPaint::kButt_Cap);
    const auto internal_stroke = skpathutils::FillPathWithPaint(internal.detach(), centered);
    const auto clipped_internal = Op(internal_stroke, *boundary, kIntersect_SkPathOp);
    return clipped_internal
        ? Op(*aligned_boundary, *clipped_internal, kUnion_SkPathOp) : std::nullopt;
  };
  auto& cache = mesh_stroke_cache();
  const auto topology_generation = topology ? topology->getGenerationID() : 0;
  const auto found = std::ranges::find_if(cache.entries, [&](const auto& entry) {
    return entry.generation == path.getGenerationID() &&
        entry.topology_generation == topology_generation &&
        entry.fill_type == path.getFillType() && entry.alignment == alignment &&
        entry.paint == outline_paint;
  });
  SkPath resolved_coverage;
  if (found != cache.entries.end()) {
    resolved_coverage = found->coverage;
    cache.entries.splice(cache.entries.begin(), cache.entries, found);
    ++metrics.mesh_stroke_cache_hits;
  } else {
    ++metrics.mesh_stroke_builds;
    const auto coverage = build_coverage();
    if (!coverage) return false;
    resolved_coverage = *coverage;
    const auto bytes = sizeof(MeshStrokeCache::Entry) + coverage->approximateBytesUsed();
    // Retain multiple meshes/styles across redraws without growing with an
    // animation's history. Oversized coverage is drawn only for this call.
    if (bytes <= MeshStrokeCache::kMaxBytes) {
      while (!cache.entries.empty() &&
          (cache.entries.size() >= MeshStrokeCache::kMaxEntries ||
           cache.bytes > MeshStrokeCache::kMaxBytes - bytes)) {
        cache.bytes -= cache.entries.back().bytes;
        cache.entries.pop_back();
      }
      cache.entries.push_front({path.getGenerationID(), topology_generation,
          path.getFillType(), alignment, outline_paint, *coverage, bytes});
      cache.bytes += bytes;
    }
  }
  metrics.mesh_stroke_cache_bytes = cache.bytes;
  SkPaint fill = paint;
  fill.setStyle(SkPaint::kFill_Style);
  fill.setPathEffect(nullptr);
  canvas.drawPath(resolved_coverage, fill);
  ++metrics.draw_calls;
  return true;
}

}  // namespace vecto::renderer::detail
