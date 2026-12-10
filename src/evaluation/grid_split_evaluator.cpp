#include "grid_split_evaluator.hpp"
#include "vecto/geometry/grid_split.hpp"

#include <algorithm>
#include <memory>

namespace vecto::core {
namespace {
bool overlaps(Rect a, Rect b) {
  return a.x + a.width >= b.x && b.x + b.width >= a.x &&
      a.y + a.height >= b.y && b.y + b.height >= a.y;
}

void append(CanonicalPath& output, const CanonicalPath& piece) {
  const auto offset = output.elements.size();
  output.bounds = united(output.bounds, piece.bounds);
  output.elements.insert(output.elements.end(), piece.elements.begin(), piece.elements.end());
  const auto ranges = [offset](auto& destination, const auto& source) {
    for (auto entry : source) {
      entry.first += offset; entry.end += offset; destination.push_back(std::move(entry));
    }
  };
  ranges(output.selections, piece.selections);
  ranges(output.point_anchors, piece.point_anchors);
  ranges(output.contour_sources, piece.contour_sources);
  for (auto span : piece.cubic_sources) {
    span.element += offset; output.cubic_sources.push_back(std::move(span));
  }
}
}  // namespace

geometry::GenerateResult evaluate_grid_split(const std::vector<CanonicalPath>& paths,
    const GenerateModifierIntent& intent, const geometry::GenerateEvaluationContext& context,
    std::size_t segment_budget) {
  geometry::GenerateResult result;
  const bool nested = intent.grid_pattern == GridSplitPattern::nested;
  geometry::GridCells cells;
  if (nested) cells = geometry::make_nested_grid_cells(intent, context);
  else {
    auto uniform = geometry::make_grid_cells(intent);
    for (std::size_t i = 0; i < uniform.size(); ++i)
      cells.cells.push_back({std::move(uniform[i]), i, 0});
  }
  if (cells.overflow) { result.overflow = true; return result; }
  struct Source {
    std::shared_ptr<const CanonicalPath> path;
    bool closed{};
    std::optional<std::size_t> combined;
    geometry::GridCellClipper clip;
  };
  std::vector<Source> sources;
  for (const auto& path : paths)
    sources.push_back({std::make_shared<const CanonicalPath>(path),
        std::ranges::any_of(path.elements, [](const auto& e) { return e.verb == PathVerb::close; }), {}, {}});
  for (auto& source : sources) if (source.closed)
    source.clip = geometry::prepare_grid_cell_clipper(*source.path, intent.grid_output, intent.grid_fit);
  const bool shared = grid_shared_borders(intent);
  std::vector<std::size_t> order;
  for (std::size_t i = 0; i < sources.size(); ++i) order.push_back(i);
  if (!nested) std::ranges::stable_sort(order, [&](auto a, auto b) { return sources[a].closed > sources[b].closed; });
  std::size_t segments{}, work{};
  // Random transform Fields are read at each cell's center.
  const bool spatial = context.parameter_influence || context.parameter_value;
  GenerateModifierIntent cell_intent = spatial ? intent : GenerateModifierIntent{};
  const auto random_intent = [&](const geometry::GridCell& cell, std::uint32_t key) -> const GenerateModifierIntent& {
    if (!spatial) return intent;
    const Point center{cell.path.bounds.x + cell.path.bounds.width * .5,
                       cell.path.bounds.y + cell.path.bounds.height * .5};
    const auto value = [&](std::string_view property, double base) {
      return context.value(property, base, center, key);
    };
    cell_intent.random_offset = {std::clamp(value(kGridRandomOffsetX, intent.random_offset.x), -1.0e9, 1.0e9),
                                 std::clamp(value(kGridRandomOffsetY, intent.random_offset.y), -1.0e9, 1.0e9)};
    cell_intent.random_scale = std::clamp(value(kGridRandomScale, intent.random_scale), -1.0e9, 1.0e9);
    cell_intent.random_rotation = std::clamp(value(kGridRandomRotation, intent.random_rotation), -1.0e9, 1.0e9);
    cell_intent.random_scale_bias = std::clamp(value(kGridRandomScaleBias, intent.random_scale_bias), -1.0, 1.0);
    return cell_intent;
  };
  const auto process_cell = [&](const geometry::GridCell& cell, std::size_t index) {
    const auto append_piece = [&](CanonicalPath piece) {
      // Tree identity, rather than leaf ordinal, keeps random transforms stable
      // when another branch gains or loses cells.
      const auto key = static_cast<std::uint32_t>(cell.key ^ (cell.key >> 32U));
      if (!shared) piece = geometry::transform_grid_piece(piece, random_intent(cell, key), key);
      segments += std::ranges::count_if(piece.elements,
          [](const auto& e) { return e.verb != PathVerb::move && e.verb != PathVerb::close; });
      if (segments > segment_budget) { result.overflow = true; return; }
      auto& source = sources[index];
      if (shared && source.closed && source.combined)
        append(result.paths[*source.combined].path, piece);
      else {
        if (shared && source.closed) source.combined = result.paths.size();
        result.paths.push_back({std::move(piece), geometry::GenerateRole::primary, index});
      }
    };
    const auto& source = sources[index];
    if (++work > 1'000'000) { result.overflow = true; return; }
    if (!overlaps(source.path->bounds, cell.path.bounds)) return;
    if (source.closed) {
      auto clipped = source.clip(cell);
      if (!clipped.elements.empty()) append_piece(std::move(clipped));
    } else {
      for (auto fragment : geometry::clip_open_path_to_rect(*source.path, cell.path.bounds)) {
        append_piece(std::move(fragment));
        if (result.overflow) return;
      }
    }
  };
  if (nested) {
    for (const auto index : order) {
      const auto& source = sources[index];
      geometry::GridCells fitted;
      const auto* source_cells = &cells.cells;
      if (source.closed && intent.grid_output == GridSplitOutput::whole_cells) {
        auto intersection = geometry::prepare_grid_cell_clipper(*source.path, GridSplitOutput::clipped, intent.grid_fit);
        fitted = geometry::make_nested_grid_cells(intent, context, geometry::kMaximumNestedGridCells, [&](const auto& cell) {
          if (++work > 1'000'000) { result.overflow = true; return false; }
          if (!overlaps(source.path->bounds, cell.path.bounds) || !source.clip(cell).elements.empty()) return false;
          return intent.grid_fit == GridSplitFit::bounding_box || !intersection(cell).elements.empty();
        });
        if (fitted.overflow || result.overflow) { result.overflow = true; return result; }
        source_cells = &fitted.cells;
      }
      for (const auto& cell : *source_cells) {
        process_cell(cell, index);
        if (result.overflow) return result;
      }
    }
  } else {
    for (const auto& cell : cells.cells) for (const auto index : order) {
      process_cell(cell, index);
      if (result.overflow) return result;
    }
  }
  if (nested) std::ranges::stable_sort(result.paths, {}, &geometry::GeneratePath::source_index);
  return result;
}

}  // namespace vecto::core
