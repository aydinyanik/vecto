#pragma once
#include "vecto/core/evaluator.hpp"
#include <algorithm>

namespace vecto::core {
inline bool maze_descendant(const Document& document, Uuid id, const Uuid& root) {
  for (std::optional<Uuid> current{id}; current; current=document.parent_of(*current))
    if (*current==root) return true;
  return false;
}
inline std::shared_ptr<const CanonicalPath> maze_source_path(const Document& document,
    const GenerateModifierIntent& maze, const DrawItem& item) {
  // Pattern Grid's default display is a deduplicated wireframe. Ask the same
  // sampled primitive for disposable closed tiles, without altering its intent.
  const auto* primitive = document.find_primitive(item.source.text().empty() ? item.owner : item.source);
  if (maze.maze.layout != MazeLayout::input_cells || !primitive ||
      primitive->kind != PrimitiveKind::pattern_grid ||
      std::ranges::any_of(item.modifiers, [&](const auto& id) { return id != maze.id; }) ||
      primitive->pattern_grid.output == PatternGridOutput::cells) return item.path;
  auto cells = *primitive;
  cells.pattern_grid.output = PatternGridOutput::cells;
  return std::make_shared<const CanonicalPath>(make_pattern_grid_path(cells));
}
inline bool maze_cutter_item(const Document& document,const GenerateModifierIntent& maze,const DrawItem& item) {
  return maze.maze.cutters && (maze_descendant(document,item.owner,*maze.maze.cutters) ||
      maze_descendant(document,item.source,*maze.maze.cutters) || maze_descendant(document,item.instance_source_root,*maze.maze.cutters));
}
}  // namespace vecto::core
