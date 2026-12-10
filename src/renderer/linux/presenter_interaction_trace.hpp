#pragma once
// The canvas presenter's lines of the interaction trace (vecto/core/interaction_trace.hpp,
// docs/workflows/interaction-trace.md). Each call is one branch when the trace is off.

#include "../skia_scene_draw.hpp"

#include "include/gpu/ganesh/GrTypes.h"

#include <cstdint>

namespace vecto::renderer::linux_platform {

// DRAW: what a canvas frame drew (`deferred`: rasters its navigation budget left out).
void trace_scene_draw(const SceneDrawMetrics& drawn, bool budgeted, std::uint64_t deferred, bool tiled,
                      bool full_redraw);
// FRAME, then GPU_DONE when the GPU has finished the work `flush` submits. `begin` is the
// interaction_trace_now() at which the frame started; `flush` must have no finished proc yet.
void trace_frame(GrFlushInfo& flush, double begin, bool redraw, int quality);

}  // namespace vecto::renderer::linux_platform
