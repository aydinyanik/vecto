#pragma once
// The FX Graph Merge node (docs/features/fx-graph.md, section 14).

#include "include/core/SkRefCnt.h"

class SkShader;
class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
}  // namespace vecto::core

namespace vecto::renderer::detail {

// Merges `front` (Front after its transform, in the stage raster) into `current`, which
// holds Back, with the Merge's Apply Mode, Operator, Blend, gains and channels. Normal
// takes one draw; other Apply Modes take one more when Blend or a channel toggle mixes
// Back back in.
void draw_fx_graph_merge(SkSurface& current, const core::EvaluatedEffect& merge, sk_sp<SkShader> front);

}  // namespace vecto::renderer::detail
