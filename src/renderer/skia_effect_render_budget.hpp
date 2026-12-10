#pragma once

#include "vecto/core/content_fingerprint.hpp"

#include <cstdint>
#include <vector>

namespace vecto::renderer {

// Spreads the effect rasters a moved view is missing over several frames.
//
// A frame that pans or zooms renders rasters until `pixels_per_pass` is used up and leaves the
// rest for the next pass; the presenter shows the last sharp picture moved to the new view
// meanwhile. Rasters stay in the effect cache between passes, so the pass that finds none
// missing draws the real frame. Edits, playback and output never use a budget.
class EffectRenderBudget final {
 public:
  // About 20 ms of GPU time at the measured 3 ms per megapixel of effect raster.
  static constexpr std::uint64_t kPixelsPerPass = 6'000'000;

  explicit EffectRenderBudget(std::uint64_t pixels_per_pass = kPixelsPerPass) noexcept
      : limit_(pixels_per_pass) {}

  // Another view or scene: earlier passes say nothing about this one.
  void begin_sequence() noexcept;
  // `may_render` false: a pass that only finds out whether anything is missing (the view is
  // still moving). It leaves every missing raster out and does not count as an attempt.
  void begin_pass(bool may_render = true) noexcept;

  // Rasters this pass left for a later one.
  [[nodiscard]] std::uint64_t deferred() const noexcept { return deferred_; }
  // Passes no longer make progress (a raster the cache did not keep was rendered again, or
  // the sequence ran too long): the next frame must render everything at once.
  [[nodiscard]] bool stuck() const noexcept { return stuck_; }

  // Effect renderer only.
  [[nodiscard]] bool exhausted() const noexcept { return !may_render_ || spent_ >= limit_; }
  void charge(std::uint64_t pixels, const core::ContentFingerprint& raster);
  void defer() noexcept { ++deferred_; }

 private:
  static constexpr std::uint32_t kMaximumPasses = 240;

  std::uint64_t limit_;
  std::uint64_t spent_{};
  std::uint64_t deferred_{};
  std::uint32_t passes_{};
  bool stuck_{};
  bool may_render_{true};
  std::vector<core::ContentFingerprint> rendered_;  // this sequence's rasters
};

// Applies `budget` (null for none) to the effect rasters drawn while it is alive.
class EffectRenderBudgetScope final {
 public:
  explicit EffectRenderBudgetScope(EffectRenderBudget* budget) noexcept;
  ~EffectRenderBudgetScope();
  EffectRenderBudgetScope(const EffectRenderBudgetScope&) = delete;
  EffectRenderBudgetScope& operator=(const EffectRenderBudgetScope&) = delete;

 private:
  EffectRenderBudget* previous_;
  bool previous_blocked_;
};

namespace detail {

[[nodiscard]] EffectRenderBudget* effect_render_budget() noexcept;
// False inside a raster's own stages: what they render (mask sources, echo and denoise
// samples) feeds caches of their own and is never left out.
[[nodiscard]] bool effect_deferral_allowed() noexcept;

// A raster's stages run with deferral blocked; the artwork it draws as its input may defer
// again when the raster itself could have been deferred.
class EffectDeferralScope final {
 public:
  explicit EffectDeferralScope(bool allowed) noexcept;
  ~EffectDeferralScope();
  EffectDeferralScope(const EffectDeferralScope&) = delete;
  EffectDeferralScope& operator=(const EffectDeferralScope&) = delete;

 private:
  bool previous_blocked_;
};

}  // namespace detail
}  // namespace vecto::renderer
