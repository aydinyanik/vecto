#pragma once
// The FX Graph scheduler (docs/features/fx-graph.md, section 4): follows a schedule
// compiled in core. A step whose input has no other reader runs in place on it; each
// additional reader gets an explicit copy; every held result is released after its last
// reader runs.

#include "skia_graph_side_image.hpp"

#include "include/core/SkRefCnt.h"

#include <functional>
#include <span>
#include <vector>

class SkImage;
class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
struct EvaluatedFxGraph;
}  // namespace vecto::core

namespace vecto::renderer {
struct SceneDrawMetrics;
}  // namespace vecto::renderer

namespace vecto::renderer::detail {

class StageSurfaces;
class FxBranchReuse;

struct FxGraphStages final {
  // Runs one filter on `current` (masks included). `sides` holds the images wired into its
  // side inputs, in core::fx_graph_side_inputs order (null where nothing is wired); `mask`
  // is its Mask input.
  std::function<void(const core::EvaluatedEffect&, std::span<const sk_sp<SkImage>> sides, const GraphSideImage& mask)>
      filter;
  // Merges `front` into `current` (Back) with the Merge's settings, limited by `mask`.
  std::function<void(const core::EvaluatedEffect&, const sk_sp<SkImage>& front, const GraphSideImage& mask)> merge;
  // Output's wired Mask input, with the FX Graph's own Mask settings: limits the graph's
  // result in `current`, `input` being the container's input (what a Contribution mask
  // mixes back to).
  std::function<void(const core::EvaluatedEffect& container, const sk_sp<SkImage>& mask, const sk_sp<SkImage>& input)>
      output;
};

// `current` holds the container's input on entry and the graph's result on return.
// `container` is the FX Graph's evaluated entry; `effects` is the Style's evaluated list. Returns whether any filter or Merge ran; false
// with `current` unchanged when a surface could not be allocated. With `reuse`, kept results of
// unchanged branches stand in for their steps (skia_fx_branch_cache.hpp).
bool run_fx_graph(const core::EvaluatedEffect& container, const core::EvaluatedFxGraph& graph,
                  const std::vector<core::EvaluatedEffect>& effects,
                  sk_sp<SkSurface>& current, const sk_sp<SkImage>& original, StageSurfaces& surfaces,
                  int width, int height, SceneDrawMetrics& metrics, const FxGraphStages& stages,
                  FxBranchReuse* reuse = nullptr);

}  // namespace vecto::renderer::detail
