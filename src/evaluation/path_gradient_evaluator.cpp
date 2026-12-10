#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"

#include <algorithm>

namespace vecto::core {

void RectangleEvaluator::prepare_path_length_materials(
    DrawItem& item, EvaluationMetrics& update,
    std::optional<EvaluationWarning>& warning) {
  // A Paint Layer's path is only its tile frame and draws as pixels: any
  // vector Stroke on it is never drawn, so never evaluate a brush along it.
  if (!item.path || item.paint_raster) return;
  const auto needs_table = [](const EvaluatedAppearanceEntry& entry) {
    if (entry.perspective_stroke) return false;
    return geometry::uses_variable_width_stroke(entry) || (entry.path_length_material &&
        entry.path_length_material->kind != PathLengthMaterialKind::unknown &&
        entry.path_length_material->mode == PathGradientMode::along_curve);
  };
  const auto prepare = [&](EvaluatedAppearanceEntry& entry) {
    if (!needs_table(entry)) return;
    bool hit{};
    entry.path_length_table = arc_length_cache_.get(item.path, quality_, &hit);
    if (hit) {
      ++update.arc_length_cache_hits;
    } else if (entry.path_length_table) {
      ++update.arc_length_cache_misses;
      ++update.arc_length_table_builds;
      update.arc_length_evaluated_segments +=
          entry.path_length_table->evaluated_segments;
    }
    if (!entry.path_length_table) {
      if (!warning)
        warning = EvaluationWarning{item.owner,
            "Path Length table evaluation failed; the first stop is used", false};
      return;
    }
    if (entry.brush_family != BrushFamily::none) {
      entry.brush_coverage = std::make_shared<const geometry::BrushCoverage>(
          geometry::evaluate_brush(entry, *item.path, *entry.path_length_table, item.world_matrix));
      if (entry.brush_coverage->approximate && !warning)
        warning = EvaluationWarning{item.owner, "Brush preview reached its coverage budget", false};
    }
    const bool zero = entry.path_length_table->contours.empty() ||
        std::ranges::all_of(entry.path_length_table->contours,
                            [](const geometry::ArcLengthContour& contour) {
                              return contour.length <= 0.0;
                            });
    if (zero && !warning) {
      warning = EvaluationWarning{item.owner,
          "Path Length mapping has no nonzero contour; the first stop is used", false};
    } else if (entry.path_length_table->approximate && !warning) {
      warning = EvaluationWarning{item.owner,
          "Path Length mapping reached its bounded subdivision depth and is approximate", false};
    }
  };
  if (std::ranges::any_of(item.appearance_program.view(), needs_table))
    for (auto& entry : item.appearance_program) prepare(entry);
  if (std::ranges::any_of(item.style_program.view(), [&](const auto& style) {
        return std::ranges::any_of(style.entries.view(), needs_table);
      })) for (auto& style : item.style_program)
    if (std::ranges::any_of(style.entries.view(), needs_table))
      for (auto& entry : style.entries) prepare(entry);
  update_appearance_visual_bounds(item);
}

}  // namespace vecto::core
