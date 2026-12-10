#pragma once
// An image an FX Graph wires into one of a filter's side inputs (docs/features/fx-graph.md,
// section 4). It lies in the same raster frame as the filter's primary input.

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"

#include <span>
#include <string_view>

namespace vecto::core {
struct EvaluatedEffect;
}  // namespace vecto::core

namespace vecto::renderer::detail {

struct GraphSideImage final {
  // The socket is wired: `image` replaces the source the picker chooses.
  bool wired{};
  // Null when the wired result is transparent.
  sk_sp<SkImage> image;
};

// The images wired into a stage's side inputs, in core::fx_graph_side_inputs order (null
// where nothing is wired). Empty outside FX Graphs.
using GraphSideImages = std::span<const sk_sp<SkImage>>;

// The side input of `effect` that overrides the picker `property`.
[[nodiscard]] GraphSideImage graph_side_image(const core::EvaluatedEffect& effect, GraphSideImages images,
                                              std::string_view property);

}  // namespace vecto::renderer::detail
