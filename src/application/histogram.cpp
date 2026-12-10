#include "vecto/application/histogram.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::application {
namespace {
bool component_domain(HistogramDomain domain) {
  return domain == HistogramDomain::luminosity || domain == HistogramDomain::saturation;
}
HistogramStatus completed_status(const HistogramResult& result) {
  return result.weight[component_domain(result.request.domain) ? 0 : 3] > 0
      ? HistogramStatus::ready : HistogramStatus::empty;
}
}
HistogramService& HistogramService::instance() { static HistogramService service; return service; }
std::uint64_t HistogramService::subscribe(const HistogramRequest& request) {
  std::lock_guard lock(mutex_);
  auto found = std::ranges::find(entries_, request, &Entry::request);
  if (found == entries_.end()) {
    // At most 128 results, including optional 64² color scopes, stay below 8 MiB.
    if (entries_.size() >= 128) {
      auto victim = entries_.end();
      for (auto it = entries_.begin(); it != entries_.end(); ++it)
        if (!it->users && (victim == entries_.end() || it->sequence < victim->sequence)) victim = it;
      if (victim == entries_.end()) return 0;
      entries_.erase(victim);
    }
    entries_.push_back({.id = ++sequence_, .request = request});
    found = entries_.end() - 1;
  }
  ++found->users; found->sequence = ++sequence_; found->unresolved = true;
  const auto id = ++sequence_;
  subscriptions_.push_back({id, found->id});
  return id;
}
void HistogramService::unsubscribe(std::uint64_t id) {
  std::lock_guard lock(mutex_);
  const auto sub = std::ranges::find(subscriptions_, id, &Subscription::id);
  if (sub == subscriptions_.end()) return;
  const auto entry = std::ranges::find(entries_, sub->entry, &Entry::id);
  if (entry != entries_.end() && --entry->users == 0) std::erase(pending_, entry->id);
  subscriptions_.erase(sub);
}
void HistogramService::invalidate(std::uint64_t id, std::uint64_t revision) {
  std::lock_guard lock(mutex_);
  const auto sub = std::ranges::find(subscriptions_, id, &Subscription::id);
  if (sub == subscriptions_.end()) return;
  auto& entry = *std::ranges::find(entries_, sub->entry, &Entry::id);
  if (entry.revision == revision) return;
  entry.revision = revision; entry.unresolved = true;
  entry.status = entry.result ? HistogramStatus::stale : HistogramStatus::pending;
}
HistogramSnapshot HistogramService::snapshot(std::uint64_t id) const {
  std::lock_guard lock(mutex_);
  const auto sub = std::ranges::find(subscriptions_, id, &Subscription::id);
  if (sub == subscriptions_.end()) return {HistogramStatus::unavailable, {}};
  const auto& entry = *std::ranges::find(entries_, sub->entry, &Entry::id);
  return {entry.unresolved && entry.result ? HistogramStatus::stale : entry.status, entry.result};
}
std::vector<HistogramWork> HistogramService::requests(std::uint64_t session, const core::Uuid& owner) const {
  std::lock_guard lock(mutex_);
  std::vector<HistogramWork> result;
  for (const auto& entry : entries_)
    if (entry.users && entry.request.source.session == session && entry.request.source.owner == owner)
      result.push_back({entry.id, 0, 0, entry.request});
  return result;
}
std::optional<HistogramWork> HistogramService::resolve(const HistogramWork& work,
    std::uint64_t generation, Clock::time_point now) {
  std::lock_guard lock(mutex_);
  const auto found = std::ranges::find(entries_, work.entry, &Entry::id);
  if (found == entries_.end() || !found->users) return {};
  auto& entry = *found;
  entry.unresolved = false; entry.generation = generation;
  const auto& r = entry.request;
  if ((r.domain != HistogramDomain::encoded_srgb && r.domain != HistogramDomain::linear_srgb && !component_domain(r.domain)) ||
      (r.color_analysis && component_domain(r.domain)) ||
      r.bins != 256 || r.minimum != 0 || r.maximum != 1 || r.sample_budget < 1 || r.sample_budget > 4096 ||
      (r.pick && (!r.color_analysis || !std::isfinite(r.pick->world.x) || !std::isfinite(r.pick->world.y) ||
                  !std::isfinite(r.pick->radius) || r.pick->radius<0))) {
    std::erase(pending_, entry.id);
    entry.status = HistogramStatus::unavailable; entry.result.reset(); return {};
  }
  if (entry.result && entry.result->input_generation == generation) {
    std::erase(pending_, entry.id);
    entry.status = completed_status(*entry.result);
    return {};
  }
  entry.status = entry.result ? HistogramStatus::stale : HistogramStatus::pending;
  if (std::ranges::find(pending_, entry.id) == pending_.end()) {
    const auto same_source = std::ranges::find_if(pending_, [&](auto id) {
      const auto queued = std::ranges::find(entries_, id, &Entry::id);
      return queued != entries_.end() && queued->request.source == r.source;
    });
    if (same_source != pending_.end()) *same_source = entry.id;
    else if (pending_.size() < 2) pending_.push_back(entry.id);
    else return {};
  }
  if (running_.size() >= 2 || std::ranges::any_of(running_, [&](const auto& job) {
        return job.request.source == r.source;
      }) || std::ranges::any_of(entries_, [&](const auto& other) {
        return other.request.source == r.source && now-other.last_started < std::chrono::milliseconds(100);
      })) return {};
  std::erase(pending_, entry.id);
  entry.last_started = now;
  auto job = HistogramWork{entry.id, ++sequence_, generation, entry.request};
  running_.push_back(job);
  return job;
}
void HistogramService::complete(const HistogramWork& work, std::shared_ptr<const HistogramResult> result) {
  std::lock_guard lock(mutex_);
  const auto job = std::ranges::find(running_, work.ticket, &HistogramWork::ticket);
  if (job == running_.end()) return;
  running_.erase(job);
  const auto found = std::ranges::find(entries_, work.entry, &Entry::id);
  if (found == entries_.end() || !found->users || found->unresolved || found->generation != work.input_generation) return;
  if (!result || result->request != found->request || result->input_generation != found->generation) {
    std::erase(pending_, found->id);
    found->status = HistogramStatus::unavailable; return;
  }
  std::erase(pending_, found->id);
  found->result = std::move(result); found->sequence = ++sequence_;
  found->status = completed_status(*found->result);
}
void HistogramService::unavailable(const HistogramWork& work) {
  std::lock_guard lock(mutex_);
  const auto found = std::ranges::find(entries_, work.entry, &Entry::id);
  if (found == entries_.end()) return;
  std::erase(pending_, found->id);
  found->unresolved = false; found->status = HistogramStatus::unavailable;
}
void HistogramService::finish_frame(std::uint64_t session, const std::vector<std::uint64_t>& seen) {
  std::lock_guard lock(mutex_);
  for (auto& entry : entries_)
    if (entry.users && entry.request.source.session == session && entry.unresolved &&
        std::ranges::find(seen, entry.id) == seen.end()) {
      std::erase(pending_, entry.id);
      entry.unresolved = false; entry.status = HistogramStatus::unavailable; entry.result.reset();
    }
}
bool HistogramService::needs_render(std::uint64_t session) const {
  std::lock_guard lock(mutex_);
  return std::ranges::any_of(entries_, [&](const auto& entry) {
    return entry.users && entry.request.source.session == session &&
        (entry.unresolved || ((entry.status == HistogramStatus::pending || entry.status == HistogramStatus::stale) &&
         !std::ranges::any_of(running_, [&](const auto& job) { return job.entry == entry.id; })));
  });
}
bool HistogramService::watching() const {
  std::lock_guard lock(mutex_);
  return std::ranges::any_of(entries_, [](const auto& entry) { return entry.users > 0; });
}
std::size_t HistogramService::in_flight() const { std::lock_guard lock(mutex_); return running_.size(); }
} // namespace vecto::application
