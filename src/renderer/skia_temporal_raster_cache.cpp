#include "skia_temporal_raster_cache.hpp"
#include "skia_render_caches.hpp"
#include "vecto/core/evaluated_input.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "include/core/SkCanvas.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <list>
#include <mutex>
namespace vecto::renderer::detail {
namespace {
constexpr std::size_t kTemporalRasterBudget = 512ULL << 20;
struct Entry final {
  GrDirectContext::DirectContextID context;
  std::string identity;
  std::shared_ptr<const core::DrawItem> input;
  std::vector<sk_sp<SkImage>> rasters;
  std::shared_ptr<void> lease, cpu_lease;
  std::size_t bytes{};
};
struct Cache final {
  std::mutex mutex;
  std::list<Entry> entries; // most recent first
  std::size_t bytes{};
};
Cache& cache() {
  // One cache per GPU-context owner, so eviction releases images on the thread
  // and context that created them. Entries release ledger reservations during
  // destruction: initialize the ledger before any owner can retain them.
  (void)core::PlaybackCache::instance();
  return render_caches().get<Cache>();
}
std::optional<GrDirectContext::DirectContextID> context_of(SkCanvas& canvas) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || direct->abandoned()) return {};
  return direct->directContextID();
}
} // namespace

std::optional<std::vector<sk_sp<SkImage>>> find_temporal_rasters(SkCanvas& canvas, const std::string& identity,
    const std::shared_ptr<const core::DrawItem>& input) {
  const auto context = context_of(canvas);
  if (!context || identity.empty() || !input) return {};
  auto& store = cache();
  std::lock_guard lock(store.mutex);
  for (auto it = store.entries.begin(); it != store.entries.end(); ++it)
    if (it->context == *context && it->identity == identity &&
        (it->input == input || core::same_evaluated_input(*input, *it->input))) {
      store.entries.splice(store.entries.begin(), store.entries, it);
      return store.entries.front().rasters;
    }
  return {};
}

void store_temporal_rasters(SkCanvas& canvas, std::string identity, std::shared_ptr<const core::DrawItem> input,
    std::vector<sk_sp<SkImage>> rasters) {
  const auto context = context_of(canvas);
  if (!context || identity.empty() || !input) return;
  std::size_t gpu_bytes{};
  for (const auto& raster : rasters) {
    if (!raster) return;
    gpu_bytes += raster->imageInfo().computeMinByteSize();
  }
  core::EvaluatedScene retained; retained.items = {*input};
  const auto cpu_bytes = core::playback_scene_size(retained);
  const auto bytes = gpu_bytes + cpu_bytes;
  if (bytes > kTemporalRasterBudget) return;
  auto& store = cache();
  std::lock_guard lock(store.mutex);
  while (!store.entries.empty() && store.bytes + bytes > kTemporalRasterBudget) {
    store.bytes -= store.entries.back().bytes; store.entries.pop_back();
  }
  // A full shared ledger first gives up this cache's oldest frames; a window slides
  // forward, so they are the least likely to return. Otherwise use once, do not retain.
  std::shared_ptr<void> lease, cpu_lease;
  for (;;) {
    if (!lease) lease = core::PlaybackCache::instance().reserve(gpu_bytes, false, true);
    if (lease && !cpu_lease) cpu_lease = core::PlaybackCache::instance().reserve(cpu_bytes, false, false);
    if ((lease && cpu_lease) || store.entries.empty()) break;
    store.bytes -= store.entries.back().bytes; store.entries.pop_back();
  }
  if (!lease || !cpu_lease) return;
  Entry entry; entry.context = *context; entry.identity = std::move(identity); entry.input = std::move(input);
  entry.rasters = std::move(rasters); entry.lease = std::move(lease); entry.cpu_lease = std::move(cpu_lease);
  entry.bytes = bytes;
  store.bytes += bytes; store.entries.push_front(std::move(entry));
}

void clear_temporal_raster_cache() noexcept {
  auto& store = cache();
  std::lock_guard lock(store.mutex);
  store.entries.clear(); store.bytes = 0;
}
} // namespace vecto::renderer::detail
