#include "vecto/application/lens_flare_spot_reports.hpp"

#include <algorithm>
#include <utility>

namespace vecto::application {
std::size_t LensFlareSpotReport::active() const noexcept {
  return std::size_t(std::ranges::count(spots, LensFlareSpotState::active, &LensFlareSpot::state));
}

LensFlareSpotReports& LensFlareSpotReports::instance() {
  static LensFlareSpotReports reports;
  return reports;
}

void LensFlareSpotReports::publish(LensFlareSpotReport report) {
  std::lock_guard lock(mutex_);
  report.sequence = ++sequence_;
  // The same render replaces its earlier report; an FX keeps its kKept newest.
  std::erase_if(reports_, [&](const auto& kept) { return kept->effect == report.effect && kept->key == report.key; });
  const auto mine = std::ranges::count_if(reports_, [&](const auto& kept) { return kept->effect == report.effect; });
  if (std::size_t(mine) >= kKept) {
    const auto oldest = std::ranges::find_if(reports_, [&](const auto& kept) { return kept->effect == report.effect; });
    if (oldest != reports_.end()) reports_.erase(oldest);
  }
  reports_.push_back(std::make_shared<const LensFlareSpotReport>(std::move(report)));
  while (reports_.size() > kKept * kEffects) reports_.pop_front();
}

std::shared_ptr<const LensFlareSpotReport> LensFlareSpotReports::find(const core::Uuid& effect, std::uint64_t key) const {
  std::lock_guard lock(mutex_);
  for (auto it = reports_.rbegin(); it != reports_.rend(); ++it)
    if ((*it)->effect == effect && (*it)->key == key) return *it;
  return {};
}

std::shared_ptr<const LensFlareSpotReport> LensFlareSpotReports::latest(const core::Uuid& effect) const {
  std::lock_guard lock(mutex_);
  for (auto it = reports_.rbegin(); it != reports_.rend(); ++it)
    if ((*it)->effect == effect) return *it;
  return {};
}
} // namespace vecto::application
