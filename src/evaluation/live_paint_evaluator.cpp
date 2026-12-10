#include "vecto/core/evaluator.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <unordered_set>

// Live Fill (docs/features/fill.md section 6): the faces enclosed by line art carry
// fills drawn under the lines. The line art is the group's children, or, for a
// Live Fill without children, its parent's evaluated output.
namespace vecto::core {

std::vector<DrawItem> RectangleEvaluator::live_fill_items(const Document& document, const GroupIntent& group,
    const ArtboardIntent& artboard, const Uuid& owner, AffineTransform group_matrix, std::span<const DrawItem> lines,
    std::optional<EvaluationWarning>& nonfatal_warning) {
  if (!group.live_paint) return {};
  const auto& paint = *group.live_paint;
  const auto to_group = inverse(group_matrix);
  if (!to_group) return {};
  // Every line, once per object and path, in the group's space.
  std::vector<LivePaintSource> sources;
  std::unordered_set<LivePaintSource, LivePaintSourceHash> seen;
  ContentHasher hasher;
  hasher << paint.gap;
  for (const auto& item : lines) {
    if (!item.path || !item.paint_visible || item.paint_raster || item.image_pixels) continue;
    const auto local = compose(*to_group, item.world_matrix);
    LivePaintSource source{item.owner, item.path, local};
    if (!seen.insert(source).second) continue;
    sources.push_back(std::move(source));
    const auto fingerprint = path_fingerprint(*item.path);
    hasher << item.owner.text() << fingerprint.low << fingerprint.high << local.a << local.b << local.c << local.d
           << local.tx << local.ty;
  }
  const auto key = hasher.finish();
  std::shared_ptr<const LivePaintFaces> faces;
  if (const auto found = live_paint_cache_.find(group.id); found != live_paint_cache_.end() && found->second.key == key)
    faces = found->second.faces;
  else {
    faces = std::make_shared<const LivePaintFaces>(live_paint_faces(sources, paint.gap));
    if (live_paint_cache_.size() > 256) live_paint_cache_.clear();
    live_paint_cache_[group.id] = {key, faces};
  }
  const auto transform = decompose(group_matrix).value_or(TransformIntent{});
  const auto place = [&](const std::shared_ptr<const CanonicalPath>& path, Color color) {
    DrawItem item{owner, path, {}, transform, color, artboard.id};
    if (owner != group.id) item.source = group.id;
    item.world_matrix = group_matrix;
    item.local_bounds = path->bounds;
    item.transformed_bounds = transformed_bounds(item.local_bounds, group_matrix);
    item.visual_bounds = item.transformed_bounds;
    return item;
  };
  std::vector<DrawItem> fills;
  // The face under the Live Fill's own position, drawn with its own Fill and
  // Stroke entries. Without any entry it draws nothing.
  const auto* own_transform = document.transform_of(group.id);
  const Point seed = own_transform ? Point{own_transform->origin.x, own_transform->origin.y} : Point{};
  if (const auto face = live_paint_face_at(*faces, seed)) {
    auto region = place(faces->faces[*face].path, base_paint(document, group.id).fill.color);
    apply_appearance_program(document, group.id, region, &nonfatal_warning);
    if (!region.appearance_program.view().empty() || !region.style_program.view().empty())
      fills.push_back(std::move(region));
  }
  // Fills clicked in with the Fill tool, each following the face it was made on.
  const auto matched = match_live_paint_fills(paint.fills, *faces);
  std::vector<std::vector<std::shared_ptr<const CanonicalPath>>> paths(paint.fills.size());
  for (std::size_t f = 0; f < matched.size(); ++f)
    if (matched[f]) paths[*matched[f]].push_back(faces->faces[f].path);
  const auto emit = [&](const std::shared_ptr<const CanonicalPath>& path, const LivePaintFillIntent& fill, bool stale) {
    auto item = place(path, fill.color);
    item.stale = stale;
    // Expand: the same face stroked at twice the distance grows it under the lines.
    if (paint.expand > 0) {
      auto grown = item;
      grown.role = DrawRole::stroke;
      grown.stroke = StrokeIntent{fill.id, fill.color, paint.expand * 2, StrokeCap::round};
      const auto margin = paint.expand * std::sqrt(std::abs(group_matrix.a * group_matrix.d - group_matrix.b * group_matrix.c));
      grown.visual_bounds = {item.transformed_bounds.x - margin, item.transformed_bounds.y - margin,
                             item.transformed_bounds.width + 2 * margin, item.transformed_bounds.height + 2 * margin};
      fills.push_back(std::move(grown));
    }
    fills.push_back(std::move(item));
  };
  for (std::size_t k = 0; k < paint.fills.size(); ++k) {
    const auto& fill = paint.fills[k];
    if (paths[k].empty()) {
      // Its lines no longer enclose its face: keep the last one, marked stale.
      if (const auto last = live_paint_last_valid_.find(fill.id); last != live_paint_last_valid_.end()) emit(last->second, fill, true);
      continue;
    }
    for (const auto& path : paths[k]) emit(path, fill, false);
    if (paths[k].size() == 1) {
      if (live_paint_last_valid_.size() > 4096) live_paint_last_valid_.clear();
      live_paint_last_valid_[fill.id] = paths[k].front();
    }
  }
  return fills;
}

std::vector<DrawItem> RectangleEvaluator::apply_live_paint(const Document& document, const GroupIntent& group,
    const ArtboardIntent& artboard, const Uuid& owner, AffineTransform group_matrix, std::vector<DrawItem> items,
    std::optional<EvaluationWarning>& nonfatal_warning) {
  auto fills = live_fill_items(document, group, artboard, owner, group_matrix, items, nonfatal_warning);
  fills.insert(fills.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
  return fills;
}

}  // namespace vecto::core
