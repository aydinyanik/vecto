#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
// A live solution's ordinary transform channels are offsets in its Maze's space.
// The hierarchy still owns evaluation/appearance; the reference owns this input space.
[[nodiscard]] inline std::optional<Uuid> maze_solution_transform_source(
    const Document& document, const Uuid& owner) noexcept {
  const auto* solution=document.find_generate_modifier(owner);
  if (!solution || solution->kind!=GenerateModifierKind::maze_solution ||
      !solution->maze.solution_source) return std::nullopt;
  const auto* source=document.find_generate_modifier(*solution->maze.solution_source);
  return source && source->kind==GenerateModifierKind::maze
      ? solution->maze.solution_source : std::nullopt;
}
}  // namespace vecto::core
