#include "skia_render_caches.hpp"

#include "vecto/core/playback_cache.hpp"

#include <atomic>
#include <utility>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace vecto::renderer {
namespace {
// Binding pointers, not caches: the caches belong to the scope's owner or to
// the unscoped registry below.
thread_local RenderCaches* bound_caches{};
thread_local RenderCaches* unscoped_caches{};
thread_local GrRecordingContext* bound_context{};

struct UnscopedRegistry final {
  std::mutex mutex;
  std::unordered_map<std::thread::id, std::unique_ptr<RenderCaches>> caches;
};
UnscopedRegistry& unscoped_registry() {
  // Caches release playback-ledger reservations during destruction: initialize
  // the ledger first so it outlives this registry.
  (void)core::PlaybackCache::instance();
  static UnscopedRegistry registry;
  return registry;
}
}  // namespace

RenderCaches::RenderCaches(std::shared_ptr<solid::RenderBudget> budget) : budget_(std::move(budget)) {}
const std::shared_ptr<solid::RenderBudget>& RenderCaches::render_budget(
    const std::shared_ptr<solid::RenderBudget>& device_budget) {
  if(!budget_)budget_=device_budget;
  return budget_;
}
RenderCaches::~RenderCaches() { clear(); }

void RenderCaches::clear() noexcept {
  // Newest slots first: a cache created during another cache's work may hold
  // resources derived from it.
  while (!slots_.empty()) slots_.pop_back();
}

std::size_t RenderCaches::allocate_slot() noexcept {
  static std::atomic<std::size_t> next{};
  return next.fetch_add(1, std::memory_order_relaxed);
}

RenderCacheScope::RenderCacheScope(RenderCaches& caches, GrRecordingContext* context) noexcept
    : previous_(bound_caches), previous_context_(bound_context) {
  bound_caches = &caches;
  bound_context = context;
}
RenderCacheScope::~RenderCacheScope() { bound_caches = previous_; bound_context = previous_context_; }

namespace detail {
GrRecordingContext* render_context() noexcept { return bound_context; }
RenderCaches& render_caches() {
  if (bound_caches) return *bound_caches;
  if (!unscoped_caches) {
    auto& registry = unscoped_registry();
    const std::scoped_lock lock(registry.mutex);
    auto& owned = registry.caches[std::this_thread::get_id()];
    if (!owned) owned = std::make_unique<RenderCaches>();
    unscoped_caches = owned.get();
  }
  return *unscoped_caches;
}

void release_unscoped_render_caches() noexcept {
  if (!unscoped_caches) return;
  std::unique_ptr<RenderCaches> released;
  {
    auto& registry = unscoped_registry();
    const std::scoped_lock lock(registry.mutex);
    if (const auto found = registry.caches.find(std::this_thread::get_id()); found != registry.caches.end()) {
      released = std::move(found->second);
      registry.caches.erase(found);
    }
  }
  unscoped_caches = nullptr;
}
}  // namespace detail

}  // namespace vecto::renderer
