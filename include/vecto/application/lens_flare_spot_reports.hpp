#pragma once
#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace vecto::application {
// Bright Spots (LF-4b) reports: what the GPU detection of a rendered frame found, for the
// canvas markers and Python/MCP describe. Rendering never reads a report: the renderer
// starts a compact asynchronous transfer of the candidates' state after it has drawn
// the flare, and publishes it here when the GPU has finished. A report names the
// render it came from by `key` (the FX, the frame and the detection values), so the
// canvas shows the report of the frame it displays and keeps polling until it arrives.
enum class LensFlareSpotState : std::uint8_t {
  spaced,   // a spot suppressed by a brighter one closer than Min Spacing
  over_max, // a spot beyond Max Lights
  active    // a light
};
struct LensFlareSpot final {
  core::Point position{}; // artboard units, Offset included
  float weight{};         // the light's brightness weight 0..1 (fades included)
  LensFlareSpotState state{LensFlareSpotState::active};
  friend bool operator==(const LensFlareSpot&, const LensFlareSpot&) = default;
};
struct LensFlareSpotReport final {
  core::Uuid effect;
  std::uint64_t key{};
  std::uint64_t sequence{};       // increases with every published report
  std::size_t candidates{};       // analysis cells
  // Every spot above Threshold, in cell order; a spot that neighbouring cells share
  // across their edge is listed once.
  std::vector<LensFlareSpot> spots;
  [[nodiscard]] std::size_t active() const noexcept;
};

// Process-wide and framework-free; at most kKept reports per FX.
class LensFlareSpotReports final {
 public:
  static constexpr std::size_t kKept = 8;
  static constexpr std::size_t kEffects = 64;
  static LensFlareSpotReports& instance();
  void publish(LensFlareSpotReport);
  // The report of the render named by `key`, or null.
  [[nodiscard]] std::shared_ptr<const LensFlareSpotReport> find(const core::Uuid& effect, std::uint64_t key) const;
  // The newest report of the FX, or null.
  [[nodiscard]] std::shared_ptr<const LensFlareSpotReport> latest(const core::Uuid& effect) const;

 private:
  mutable std::mutex mutex_;
  std::deque<std::shared_ptr<const LensFlareSpotReport>> reports_; // newest last
  std::uint64_t sequence_{};
};
} // namespace vecto::application
