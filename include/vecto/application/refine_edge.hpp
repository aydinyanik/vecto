#pragma once
// Pixel Select's Refine Edge pipeline (docs/features/painting-and-animation.md),
// run off the UI thread: the targeted layer's pixels and the selection become a
// trimap, the GPU matting solver solves its unknown band, and the matte is
// finished and, for document outputs, turned into layer pixels or a Paint Field.
#include "vecto/core/pixel_selection_refine_edge.hpp"

#include <optional>
#include <stop_token>

namespace vecto::application {

struct RefineEdgeInput final {
  core::PaintLayerIntent layer;
  core::PixelMask selection;
  core::PixelMask add, erase;  // Refine Edge brush strokes
  core::PixelRect layer_domain;
  core::RefineEdgeSettings settings;
  core::RefineEdgeOutput output{core::RefineEdgeOutput::selection};
};
struct RefineEdgeOutcome final {
  core::PixelMask mask;
  std::optional<core::PaintTileMap> pixels;  // New Paint Layer
  std::optional<core::PaintFieldGrid> field;  // Mask and Paint Field
};

// Throws std::runtime_error with a user-facing message (no GPU, too large,
// canceled). Without an unknown pixel the solver is not run.
[[nodiscard]] RefineEdgeOutcome refine_edge(const RefineEdgeInput&, const core::RefineEdgeMatteSolver&,
                                            std::stop_token = {});

}  // namespace vecto::application
