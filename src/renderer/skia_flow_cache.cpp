#include "skia_flow_cache.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/evaluated_input.hpp"
#include "include/core/SkCanvas.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <list>
#include <mutex>
namespace vecto::renderer::detail {
namespace {
// Flow fields are per source-frame pair; every output frame between the pair
// reuses one estimate. Byte-bounded LRU charged to the shared GPU ledger.
constexpr std::size_t kFlowCacheBudget = 256ULL << 20;
struct FlowEntry final {
  GrDirectContext::DirectContextID context;
  std::string media;
  std::string evaluated_identity;
  double a_begin{}, b_begin{};
  std::weak_ptr<const core::ImagePixels> a, b;  // identity for sources without timestamps
  FlowSettings settings;
  FlowField field;
  std::shared_ptr<void> lease;
  std::shared_ptr<const core::DrawItem> evaluated_a, evaluated_b;
  std::shared_ptr<void> cpu_lease;
  std::size_t bytes{};
};
struct FlowCache final {
  std::mutex mutex;
  std::list<FlowEntry> entries;  // most recent first
  std::size_t bytes{};
};
FlowCache& flow_cache() {
  // One cache per GPU-context owner, so eviction releases flow textures on the
  // thread and context that created them. Entries release ledger reservations
  // during destruction: initialize the ledger before any owner can retain them.
  (void)core::PlaybackCache::instance();
  return render_caches().get<FlowCache>();
}

bool timed(const core::ImagePixels& pixels) { return pixels.frame_end > pixels.frame_begin; }
bool matches(const FlowEntry& entry, GrDirectContext::DirectContextID context, const core::DrawItem& item, const FlowSettings& settings) {
  if (entry.context != context || !(entry.settings == settings)) return false;
  const auto& a = *item.image_pixels;
  const auto& b = *item.video_retime->next;
  if (timed(a) && timed(b) && !item.video_retime->media.empty())
    return entry.media == item.video_retime->media && entry.a_begin == a.frame_begin && entry.b_begin == b.frame_begin;
  return entry.a.lock() == item.image_pixels && entry.b.lock() == item.video_retime->next;
}

}
std::optional<FlowField> cached_flow(SkCanvas& canvas, const core::DrawItem& item, const sk_sp<SkImage>& a,
    const sk_sp<SkImage>& b, const FlowSettings& settings, SceneDrawMetrics& metrics) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || direct->abandoned()) return {};
  const auto context = direct->directContextID();
  auto& cache = flow_cache();
  {
    std::lock_guard lock(cache.mutex);
    for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
      if (!matches(*it, context, item, settings)) continue;
      cache.entries.splice(cache.entries.begin(), cache.entries, it);
      ++metrics.retime_flow_cache_hits;
      return cache.entries.front().field;
    }
  }
  auto field = dis_flow_estimator().estimate(canvas, a, b, settings, metrics);
  if (!field) return {};
  ++metrics.retime_flow_estimates;
  FlowEntry entry;entry.context=context;entry.media=item.video_retime->media;
  entry.a_begin=item.image_pixels->frame_begin;entry.b_begin=item.video_retime->next->frame_begin;
  entry.a=item.image_pixels;entry.b=item.video_retime->next;entry.settings=settings;entry.field=*field;
  std::lock_guard lock(cache.mutex);
  while (!cache.entries.empty() && cache.bytes + field->bytes > kFlowCacheBudget) {
    cache.bytes -= cache.entries.back().bytes; cache.entries.pop_back();
  }
  if (field->bytes > kFlowCacheBudget) return field;
  entry.lease = core::PlaybackCache::instance().reserve(field->bytes, false, true);
  if (!entry.lease) return field;  // ledger full: use once, do not retain
  entry.bytes = field->bytes;
  cache.bytes += field->bytes;
  cache.entries.push_front(std::move(entry));
  return field;
}

std::optional<FlowField> find_evaluated_flow(SkCanvas& canvas, const std::string& identity,
    const std::shared_ptr<const core::DrawItem>& input_a, const std::shared_ptr<const core::DrawItem>& input_b,
    const FlowSettings& settings, SceneDrawMetrics& metrics) {
  auto& cache = flow_cache();
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || direct->abandoned() || identity.empty() || !input_a || !input_b) return {};
  const auto context = direct->directContextID();
  std::lock_guard lock(cache.mutex);
  for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it)
    if (it->evaluated_a && it->evaluated_b &&
        it->context == context && it->evaluated_identity == identity && it->settings == settings &&
        core::same_evaluated_input(*input_a,*it->evaluated_a) && core::same_evaluated_input(*input_b,*it->evaluated_b)) {
      cache.entries.splice(cache.entries.begin(), cache.entries, it);
      ++metrics.retime_flow_cache_hits;
      return cache.entries.front().field;
    }
  return {};
}

std::optional<FlowField> cached_evaluated_flow(SkCanvas& canvas, const std::string& identity,
    const std::shared_ptr<const core::DrawItem>& input_a, const std::shared_ptr<const core::DrawItem>& input_b,
    const sk_sp<SkImage>& a, const sk_sp<SkImage>& b, const FlowSettings& settings, SceneDrawMetrics& metrics) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || direct->abandoned()) return {};
  if (auto found = find_evaluated_flow(canvas, identity, input_a, input_b, settings, metrics)) return found;
  auto field = dis_flow_estimator().estimate(canvas, a, b, settings, metrics);
  if (!field) return {};
  ++metrics.retime_flow_estimates;
  store_evaluated_flow(canvas, identity, input_a, input_b, settings, *field);
  return field;
}
void store_evaluated_flow(SkCanvas& canvas, const std::string& identity,
    const std::shared_ptr<const core::DrawItem>& input_a, const std::shared_ptr<const core::DrawItem>& input_b,
    const FlowSettings& settings, const FlowField& field) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  if (!direct || direct->abandoned() || identity.empty() || !input_a || !input_b) return;
  auto& cache = flow_cache();
  core::EvaluatedScene retained; retained.items = {*input_a, *input_b};
  const auto cpu_bytes = core::playback_scene_size(retained);
  const auto bytes = field.bytes + cpu_bytes;
  std::lock_guard lock(cache.mutex);
  while (!cache.entries.empty() && cache.bytes + bytes > kFlowCacheBudget) {
    cache.bytes -= cache.entries.back().bytes; cache.entries.pop_back();
  }
  if (bytes > kFlowCacheBudget) return;
  auto lease = core::PlaybackCache::instance().reserve(field.bytes, false, true);
  if (!lease) return;
  auto cpu_lease = core::PlaybackCache::instance().reserve(cpu_bytes, false, false);
  if (!cpu_lease) return;
  FlowEntry entry; entry.context = direct->directContextID(); entry.evaluated_identity = identity;
  entry.settings = settings; entry.field = field; entry.lease = std::move(lease);
  entry.evaluated_a=input_a;entry.evaluated_b=input_b;entry.cpu_lease=std::move(cpu_lease);entry.bytes=bytes;
  cache.bytes += bytes; cache.entries.push_front(std::move(entry));
}

void clear_flow_cache() noexcept {
  auto& cache = flow_cache();
  std::lock_guard lock(cache.mutex);
  cache.entries.clear(); cache.bytes = 0;
}
} // namespace vecto::renderer::detail
