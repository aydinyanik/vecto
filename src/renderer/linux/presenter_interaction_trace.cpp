#include "presenter_interaction_trace.hpp"

#include "vecto/core/interaction_trace.hpp"

namespace vecto::renderer::linux_platform {

void trace_scene_draw(const SceneDrawMetrics& drawn, bool budgeted, std::uint64_t deferred, bool tiled,
                      bool full_redraw) {
  if (!core::interaction_trace_enabled()) return;
  core::interaction_trace("DRAW", "effect_hits=%llu effect_misses=%llu provisional=%d budgeted=%d deferred=%llu "
      "tiled=%d full=%d uploads=%llu", static_cast<unsigned long long>(drawn.effect_cache_hits),
      static_cast<unsigned long long>(drawn.effect_cache_misses), int(drawn.provisional_effect_stages),
      int(budgeted), static_cast<unsigned long long>(deferred), int(tiled), int(full_redraw),
      static_cast<unsigned long long>(drawn.image_uploads));
}

void trace_frame(GrFlushInfo& flush, double begin, bool redraw, int quality) {
  if (!core::interaction_trace_enabled()) return;
  core::interaction_trace("FRAME", "begin=%.2f cpu_ms=%.1f redraw=%d quality=%d", begin,
      core::interaction_trace_now() - begin, int(redraw), quality);
  flush.fFinishedContext = new double(begin);
  flush.fFinishedProc = [](void* frame_begin) {
    core::interaction_trace("GPU_DONE", "frame=%.2f", *static_cast<double*>(frame_begin));
    delete static_cast<double*>(frame_begin);
  };
}

}  // namespace vecto::renderer::linux_platform
