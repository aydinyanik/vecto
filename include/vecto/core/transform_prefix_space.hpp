#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/maze_solution_space.hpp"

namespace vecto::core {
// Pass sampled intent for gestures. This is the space in which ordinary local
// position/rotation/scale/origin channels live, not the complete object mapping.
[[nodiscard]] inline std::optional<AffineTransform> transform_input_world_matrix(
    const Document& sampled, const Uuid& owner) noexcept {
  const auto* t = sampled.transform_of(owner);
  if (!t) return std::nullopt;
  const auto source = maze_solution_transform_source(sampled, owner);
  const auto parent = source ? source : sampled.parent_of(owner);
  const auto* board = sampled.owning_artboard(owner);
  const auto world = parent ? sampled.world_matrix(*parent)
      : board ? std::optional{affine_from(board->transform)} : std::nullopt;
  return world ? std::optional{compose(compose(*world, source ? AffineTransform{} : layout_input_matrix(sampled, owner)),
                                      transform_input_matrix(*t))} : std::nullopt;
}
} // namespace vecto::core
