#pragma once
#include <cstddef>
#include <span>

namespace vecto::solid {
class RenderBudget;
// Admission for canvas rasters, including bodies/prefixes and presentation, before
// allocating either backend's film. World/film mapping is unchanged. Final output
// does not use this policy. Counts include all retained regional films and bodies.
struct PreviewRaster final {
  unsigned width{}, height{};
  std::size_t films{}, body_bytes_per_pixel{};
  bool denoise{true}; // Guides, filter copies and the shared OIDN allowance.
};
// Whether every raster fits at full physical resolution. The canvas never lowers
// resolution for memory: a refused admission stops rendering instead.
struct PreviewAdmission final {
  std::size_t required{}, available{}; // Estimated bytes of all rasters; half the ledger total.
  bool fits{};
};
[[nodiscard]] PreviewAdmission preview_memory_admission(const RenderBudget&, std::span<const PreviewRaster>);
// Replay is an optional acceleration cache, not the accumulation. Once it cannot
// retain every sample, discard it and retrace on the next prefix edit.
inline constexpr std::size_t kFilmReplayBytes=64ULL<<20;
}
