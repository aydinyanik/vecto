#pragma once
#include "vecto/core/paint_layer.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace vecto::core {

// Where Spot Healing takes its replacement from.
enum class PaintHealType : std::uint8_t {
  content_aware,    // matching detail from anywhere around the stroke
  proximity_match,  // detail from right beside the stroke
  create_texture,   // the surroundings' tone with texture made from nearby grain
};

// How the healed picture lands on the pixels under the stroke.
enum class PaintHealBlend : std::uint8_t { normal, replace, multiply, screen, darken, lighten, color, luminosity };

inline constexpr int kPaintHealDiffusionMinimum = 1;
inline constexpr int kPaintHealDiffusionMaximum = 7;

struct PaintHealOptions final {
  PaintHealType type{PaintHealType::content_aware};
  PaintHealBlend blend{PaintHealBlend::normal};
  // How far the surroundings' tone reaches into the replacement: 1 keeps the
  // source's own tone beyond the edge, 7 fully adapts it.
  int diffusion{5};
  // 0 searches every source; other values hide a different half of the sources,
  // so each gives a genuinely different result (Try Another).
  std::uint32_t variation{};
  int patch_size{8};       // cells compared per side, at every scale
  double coherence{.5};    // 0..1: how strongly a run from one source is kept
  bool adapts_tone{true};  // off: the replacement keeps its source's own tone
  // On: only color changes, and transparent pixels stay as they are. Off: the replacement
  // fills every covered pixel, transparent ones included (Content-Aware Fill).
  bool keeps_shape{true};
};

// How much of the replacement a pixel of accumulated stroke coverage shows. A flaw under
// a soft brush's falloff must still go, so only the outermost part of the edge feathers.
[[nodiscard]] constexpr float paint_heal_strength(float coverage) noexcept {
  constexpr float kFullStrengthAt = .35F;
  const float strength = coverage / kFullStrengthAt;
  return strength < 1.F ? strength : 1.F;
}

// One tile whose stroke coverage changed since the last update.
struct PaintHealCoverage final {
  PaintTileKey key{};
  const float* mask{};            // kPaintTilePixels of accumulated coverage
  std::array<int, 4> changed{};   // inclusive tile-local rectangle
};

// Replaces a stroke's pixels with detail found around it. Multi-scale PatchMatch
// finds the detail and a lighting-adaptive membrane removes the seam. Solves are
// incremental: as a stroke grows only new pixels start over, so the result stays
// stable while it is being painted, and a later full solve refines the same
// solution. Not thread-safe; all its internal work fans out on the paint lanes.
class PaintHealSolver final {
 public:
  // Reads one row of the picture being healed as linear premultiplied RGBA. It is
  // called concurrently and must return the same pixels for the solver's lifetime.
  using RowReader = std::function<void(std::int64_t x0, std::int64_t y, std::int64_t count, float* rgba)>;

  PaintHealSolver(PaintHealOptions options, RowReader read_row);
  ~PaintHealSolver();
  PaintHealSolver(const PaintHealSolver&) = delete;
  PaintHealSolver& operator=(const PaintHealSolver&) = delete;

  // Adds covered pixels. Coverage only grows during a stroke.
  void update(std::span<const PaintHealCoverage> tiles);
  // Solves at the finest scale whose covered pixels fit `pixel_budget`; 0 solves at
  // full resolution. Returns the scale reached (0 is full resolution), or -1 when
  // `cancel` stopped the solve or nothing around the stroke can supply pixels.
  int solve(std::size_t pixel_budget, const std::atomic<bool>* cancel = nullptr);
  // The healed tile as linear premultiplied RGBA at full coverage; null where the
  // stroke does not reach. Replace has already applied the stroke's soft edge,
  // so it must land with opacity and selection only: see applies_coverage().
  [[nodiscard]] const float* healed_tile(PaintTileKey key) const;
  [[nodiscard]] bool applies_coverage() const noexcept;
  // Something around the stroke could supply pixels at the last solve.
  [[nodiscard]] bool has_sources() const noexcept;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::core
