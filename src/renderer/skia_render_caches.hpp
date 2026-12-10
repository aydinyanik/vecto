#pragma once

#include <cstddef>
#include <memory>
#include <vector>

class GrRecordingContext;

namespace vecto::solid { class RenderBudget; }

namespace vecto::renderer {

// Renderer caches (converted paths, effect rasters, uploaded images, lookup
// textures, ...) owned by whoever owns the GPU context their resources live on:
// the shared canvas context, an output renderer, or a one-shot raster draw.
// Draws reach the owner bound on their thread by RenderCacheScope. Each cache
// type is a lazily created slot, so cache types stay private to their draw code.
class RenderCaches final {
 public:
  explicit RenderCaches(std::shared_ptr<solid::RenderBudget> budget = {});
  // First binding wins; retained resources must never migrate between ledgers.
  // Explicit constructor budgets support bounded test/offscreen admission.
  [[nodiscard]] const std::shared_ptr<solid::RenderBudget>& render_budget(
      const std::shared_ptr<solid::RenderBudget>& device_budget);
  ~RenderCaches();
  RenderCaches(const RenderCaches&) = delete;
  RenderCaches& operator=(const RenderCaches&) = delete;

  template <class Cache>
  Cache& get() {
    const auto index = slot_index<Cache>();
    if (index >= slots_.size()) slots_.resize(index + 1);
    auto& slot = slots_[index];
    if (!slot) slot = std::make_unique<TypedSlot<Cache>>();
    return static_cast<TypedSlot<Cache>&>(*slot).value;
  }
  // Drops every cache. Owners call it before releasing the GPU context that
  // cached resources belong to; no draw may be using these caches.
  void clear() noexcept;

 private:
  struct Slot {
    virtual ~Slot() = default;
  };
  template <class Cache>
  struct TypedSlot final : Slot {
    Cache value{};
  };
  static std::size_t allocate_slot() noexcept;
  template <class Cache>
  static std::size_t slot_index() {
    static const std::size_t index = allocate_slot();
    return index;
  }
  std::vector<std::unique_ptr<Slot>> slots_;
  std::shared_ptr<solid::RenderBudget> budget_;
};

// Binds caches for renderer draws on this thread until destruction. Scopes nest.
class RenderCacheScope final {
 public:
  explicit RenderCacheScope(RenderCaches&, GrRecordingContext* = nullptr) noexcept;
  ~RenderCacheScope();
  RenderCacheScope(const RenderCacheScope&) = delete;
  RenderCacheScope& operator=(const RenderCacheScope&) = delete;

 private:
  RenderCaches* previous_{};
  GrRecordingContext* previous_context_{};
};

namespace detail {
// The caches bound on this thread. Without a scope (tests and tools that draw
// without an owner) this thread's unscoped caches, kept until
// release_unscoped_render_caches().
[[nodiscard]] RenderCaches& render_caches();
// Context bound for this draw; null for CPU/raster canvases.
[[nodiscard]] GrRecordingContext* render_context() noexcept;
void release_unscoped_render_caches() noexcept;
}  // namespace detail

}  // namespace vecto::renderer
