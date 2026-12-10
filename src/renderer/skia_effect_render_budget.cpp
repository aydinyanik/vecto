#include "skia_effect_render_budget.hpp"

#include <algorithm>

namespace vecto::renderer {
namespace {

thread_local EffectRenderBudget* active_budget = nullptr;
thread_local bool deferral_blocked = false;

}  // namespace

void EffectRenderBudget::begin_sequence() noexcept {
  rendered_.clear();
  passes_ = 0;
  stuck_ = false;
}

void EffectRenderBudget::begin_pass(bool may_render) noexcept {
  spent_ = 0;
  deferred_ = 0;
  may_render_ = may_render;
  if (may_render && ++passes_ > kMaximumPasses) stuck_ = true;
}

void EffectRenderBudget::charge(std::uint64_t pixels, const core::ContentFingerprint& raster) {
  spent_ += pixels;
  // The cache keeps a rendered raster for the passes that follow. One that comes back as
  // missing would be rendered in every pass and starve the others.
  const bool rendered_before = std::any_of(rendered_.begin(), rendered_.end(),
      [&](const core::ContentFingerprint& earlier) { return earlier == raster; });
  if (rendered_before) {
    stuck_ = true;
    return;
  }
  rendered_.push_back(raster);
}

EffectRenderBudgetScope::EffectRenderBudgetScope(EffectRenderBudget* budget) noexcept
    : previous_(active_budget), previous_blocked_(deferral_blocked) {
  active_budget = budget;
  deferral_blocked = false;
}

EffectRenderBudgetScope::~EffectRenderBudgetScope() {
  active_budget = previous_;
  deferral_blocked = previous_blocked_;
}

namespace detail {

EffectRenderBudget* effect_render_budget() noexcept { return active_budget; }

bool effect_deferral_allowed() noexcept { return active_budget && !deferral_blocked; }

EffectDeferralScope::EffectDeferralScope(bool allowed) noexcept : previous_blocked_(deferral_blocked) {
  deferral_blocked = !allowed;
}

EffectDeferralScope::~EffectDeferralScope() { deferral_blocked = previous_blocked_; }

}  // namespace detail
}  // namespace vecto::renderer
