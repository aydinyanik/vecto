#include "vecto/core/interaction_trace.hpp"
#include "playback_cache_internal.hpp"
#include "vecto/core/cpu_budget.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "vecto/core/page_backed_memory.hpp"
#include "vecto/core/memory_watcher.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>

namespace vecto::core {
namespace {
std::atomic<std::uint64_t> next_session{1};
thread_local bool playback_worker{};
constexpr std::uint64_t mib = 1ULL << 20;
// Output-resolution frames are presented with an interaction scene keyed by their
// view; Canvas Zoom frames need the evaluated scene of the current view scale.
std::string coverage_scene_key(const PlaybackFrameKey& frame, const std::string& view) {
  return frame.key(PlaybackCacheKind::scene, playback_output_view(view) ? view : std::string{});
}
std::string frame_key_suffix(std::uint8_t quality, PlaybackCacheKind kind, std::string_view suffix) {
  return ":" + std::to_string(quality) + ":" + std::to_string(unsigned(kind)) + ":" + std::string(suffix);
}
}
PlaybackFrameSpan PlaybackFrameKey::span() const {
  if (time_map && std::isfinite(frame) && std::floor(frame) == frame) {
    const auto it = std::lower_bound(time_map->holds.begin(), time_map->holds.end(), frame,
        [](const auto& hold, double at) { return hold.last < at; });
    if (it != time_map->holds.end() && it->first <= frame) return *it;
  }
  return {frame, frame};
}
std::string PlaybackFrameKey::key(PlaybackCacheKind kind, std::string_view suffix) const {
  return playback_frame_key_prefix(*this, playback_output_view(suffix)) + std::to_string(std::bit_cast<std::uint64_t>(span().first)) +
      frame_key_suffix(quality, kind, suffix);
}
PlaybackSession::PlaybackSession() : id(next_session++) {}
PlaybackSession::~PlaybackSession() { range_stop.request_stop(); PlaybackCache::instance().close_session(id); }
PlaybackCache& PlaybackCache::instance() { static PlaybackCache cache; return cache; }
PlaybackCache::PlaybackCache() : impl_(std::make_unique<Impl>()) {
  impl_->namespace_id = std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count());
  impl_->resolve_budgets();
  impl_->memory_watch = MemoryWatcher::instance().subscribe(
      MemoryWatcher::Holder::playback_cache, [this](std::uint64_t bytes) { return impl_->give_back(bytes); });
  // The foreground/UI owns one core of the process CPU budget; cache jobs take one of the others
  // each while they run, beside the work pool's task groups, CPU leases and external decoders.
  // Background jobs leave free the cores that waiting work pool task groups and foreground decode
  // processes still lack (CpuBudget::background_reserve).
  auto& budget = CpuBudget::shared();
  impl_->metrics.worker_limit = budget.limit();
  impl_->budget_watch = budget.watch([this](unsigned cores) {
    { std::lock_guard lock(impl_->queue_mutex); }
    // One waiting worker per usable core (each retries acquire() and waits again without one).
    if (cores >= impl_->budget_waiting.load()) impl_->core_wake.notify_all();
    else for (unsigned i = 0; i < cores; ++i) impl_->core_wake.notify_one();
  }, impl_->budget_waiting);
  for (unsigned i = 0; i < impl_->metrics.worker_limit; ++i) {
    impl_->threads.emplace_back([this, &budget](std::stop_token stop) {
      while (!stop.stop_requested()) {
        std::function<void()> job;
        {
          std::unique_lock lock(impl_->queue_mutex);
          // Background jobs wait while the UI works and for a short settle after an interactive
          // frame, so the next frame of an interaction finds the cores free.
          const auto queue = [this]() -> std::deque<std::function<void()>>* {
            if (!impl_->urgent.empty()) return &impl_->urgent;
            return !impl_->foreground && !impl_->background.empty() && std::chrono::steady_clock::now() >= impl_->resume_background
                ? &impl_->background : nullptr;
          };
          const auto keep = [&](const auto* jobs) { return jobs == &impl_->background ? budget.background_reserve() : 0u; };
          const auto has_job = [&] { return impl_->stopping || queue(); };
          const auto usable = [&] {
            const auto* jobs = queue();
            return impl_->stopping || !jobs || budget.leased() + keep(jobs) < budget.limit();
          };
          // Background jobs held back only by the settle: wait for its end.
          const auto settling = [&] { return !impl_->foreground && !impl_->background.empty() && !queue(); };
          while (!impl_->stopping && !stop.stop_requested()) {
            auto* jobs = queue();
            if (!jobs) {
              if (settling()) impl_->wake.wait_until(lock, stop, impl_->resume_background, has_job);
              else impl_->wake.wait(lock, stop, [&] { return has_job() || settling(); });
              continue;
            }
            // Counted before acquire() is tried: a release or notify() either finds the count
            // (and wakes this worker) or makes the core usable that the attempt takes.
            ++impl_->budget_waiting;
            const bool taken = budget.acquire(1, keep(jobs)) != 0;
            if (!taken) impl_->core_wake.wait(lock, stop, usable);
            --impl_->budget_waiting;
            if (!taken) continue;
            job = std::move(jobs->front()); jobs->pop_front();
            ++impl_->running_jobs;
            break;
          }
          if (!job) return;
        }
        { std::lock_guard lock(impl_->mutex); ++impl_->metrics.workers;
          impl_->metrics.peak_workers = std::max(impl_->metrics.peak_workers, impl_->metrics.workers); }
        playback_worker = true;
        CpuBudget::begin_job();
        try { job(); } catch (...) { /* Cache failures are misses, never application failures. */ }
        budget.end_job();  // parks the job's decode processes
        playback_worker = false;
        { std::lock_guard lock(impl_->mutex); --impl_->metrics.workers; }
        { std::lock_guard lock(impl_->queue_mutex); --impl_->running_jobs; }
        budget.release(1);
      }
    });
  }
}
PlaybackCache::~PlaybackCache() {
  impl_->memory_watch.reset();
  { std::lock_guard lock(impl_->queue_mutex); impl_->stopping = true; }
  for (auto& thread : impl_->threads) thread.request_stop();
  impl_->wake.notify_all(); impl_->core_wake.notify_all(); impl_->threads.clear();
  impl_->budget_watch.reset();
  impl_->entries.clear(); impl_->ready.clear(); impl_->disk_accounting.reset();
}
bool PlaybackCache::on_worker() { return playback_worker; }
void PlaybackPixels::allocate(std::size_t size) { bytes = page_backed_bytes(size); }
PlaybackCpuLease PlaybackCache::reserve_cpus(unsigned requested) {
  if (on_worker()) return {};
  // One free core stays for cache jobs.
  auto& budget = CpuBudget::shared();
  const auto count = budget.acquire(requested, 1);
  if (!count) return {};
  return {count, std::shared_ptr<void>(nullptr, [&budget, count](void*) { budget.release(count); })};
}
std::uint64_t PlaybackCache::Impl::give_back(std::uint64_t bytes) {
  std::lock_guard lock(mutex);
  resolve_budgets();
  const auto before = metrics.ram;
  // A limit the user set stands: only Auto follows the machine.
  if (bytes && !preferences.ram_limit)
    metrics.ram_limit = std::min(metrics.ram_limit, std::max<std::uint64_t>(64 * mib, before > bytes ? before - bytes : 0));
  trim();
  ++metrics.revision;
  return before > metrics.ram ? before - metrics.ram : 0;
}
void PlaybackCache::Impl::resolve_budgets() {
  // MemoryWatcher re-reads memory, so another application's growth shrinks the cache
  // (see trim()).
  metrics.ram_limit = preferences.ram_limit ? preferences.ram_limit :
      std::max<std::uint64_t>(64 * mib, automatic_memory_limit(metrics.ram, MemoryWatcher::instance().latest()));
  // Keep max(2 GiB, 1/8 budget) free for other apps and transient multi-pass effect
  // targets (Video Denoise); other device memory is outside gpu_available and
  // trim() follows the budget every second.
  const auto gpu_reserve = gpu_cache_reserve(metrics.gpu_memory_budget);
  const auto automatic_gpu = !metrics.gpu_memory_budget ? 256 * mib :
      std::max<std::uint64_t>(256 * mib, gpu_available > gpu_reserve ? gpu_available - gpu_reserve : 0);
  // Unified memory shares the RAM allowance instead of receiving an independent
  // full-sized GPU pool. Explicit limits remain the user's override.
  metrics.gpu_limit = preferences.gpu_limit ? preferences.gpu_limit :
      gpu_shared ? std::min(automatic_gpu, metrics.ram_limit / 2) : automatic_gpu;
}
void PlaybackCache::set_gpu_memory_budget(std::uint64_t budget, std::uint64_t usage, bool shared_memory,
                                         std::uint64_t peak_usage) {
  std::lock_guard lock(impl_->mutex);
  if (budget) {
    // Other usage is read now. The burst above it (effect passes allocating
    // and freeing within a frame) comes from the allocator itself, so a
    // release the driver has not reported yet cannot inflate it. Hold the
    // burst for 30 readings, then let it decay (halving about every 10 s).
    const auto other = usage > impl_->metrics.gpu ? usage - impl_->metrics.gpu : 0;
    const auto burst = peak_usage > usage ? peak_usage - usage : 0;
    auto& held = impl_->held_burst_gpu;
    if (burst >= held) { held = burst; impl_->held_burst_readings = 0; }
    else if (++impl_->held_burst_readings > 30) held = burst + (held - burst) * 14 / 15;
    const auto reserved = other + held;
    impl_->metrics.gpu_memory_budget = budget;
    impl_->gpu_available = budget > reserved ? budget - reserved : 0;
    impl_->gpu_shared = shared_memory;
  }
  impl_->resolve_budgets(); impl_->trim(); ++impl_->metrics.revision;
}
void PlaybackCache::relieve_gpu(std::uint64_t bytes) {
  std::lock_guard lock(impl_->mutex); auto& m = impl_->metrics;
  m.gpu_limit = std::min(m.gpu_limit, m.gpu > bytes ? m.gpu - bytes : 0);
  impl_->trim(); ++m.revision;
}
void PlaybackCache::Impl::trim() {
  release_left_views();
  // A budget that shrank because another application needs memory evicts right
  // away, frames played last first, instead of waiting for the next admission.
  // This is a hard limit: completed coverage is not protected here.
  std::uint64_t deferred_ram{release.ram()}, deferred_gpu{release.gpu()};
  const auto over_ram = [&] { return metrics.ram > metrics.ram_limit + deferred_ram; };
  const auto over_gpu = [&] { return metrics.gpu > metrics.gpu_limit + deferred_gpu; };
  while (over_ram() || over_gpu()) {
    const bool gpu = over_gpu();
    auto victim = entries.end();
    double victim_distance = -1;
    bool victim_kept{};
    for (auto candidate = entries.begin(); candidate != entries.end(); ++candidate) {
      if (!(gpu ? candidate->second.gpu_bytes : candidate->second.ram_bytes)) continue;
      const auto& frame = candidate->second.value->frame;
      double distance = std::numeric_limits<double>::infinity();
      if (const auto session = frame.session.lock(); session && PlaybackCache::instance().valid(frame))
        distance = playback_distance(*session, frame.frame);
      // A GPU image whose pixels RAM (key + ":decoded") or disk also holds goes first: its
      // frame stays cached. Otherwise a shrinking GPU budget erases the frames played last
      // while their copies are still pending.
      const auto kind = candidate->second.value->kind;
      const bool kept = gpu && (kind == PlaybackCacheKind::frame || kind == PlaybackCacheKind::effect) &&
          (disk.contains(candidate->first) || entries.contains(candidate->first + ":decoded"));
      if (victim == entries.end() || (kept != victim_kept ? kept : distance != victim_distance
              ? distance > victim_distance : candidate->second.use < victim->second.use)) {
        victim = candidate; victim_distance = distance; victim_kept = kept;
      }
    }
    if (victim == entries.end()) return;
    const auto before_ram = metrics.ram, before_gpu = metrics.gpu;
    const auto ram = victim->second.ram_bytes, gpu_bytes = victim->second.gpu_bytes;
    const auto value = victim->second.value;
    const auto frame_prefix = value->frame.key(PlaybackCacheKind::frame);
    const auto scene_key = value->kind == PlaybackCacheKind::frame && victim->first.starts_with(frame_prefix)
        ? value->frame.key(PlaybackCacheKind::scene, victim->first.substr(frame_prefix.size())) : std::string{};
    entries.erase(victim); ++metrics.evictions;
    if (!scene_key.empty()) entries.erase(scene_key);
    // GPU releases drain on their owning render thread: count them as made.
    if (metrics.ram == before_ram) deferred_ram += ram;
    if (metrics.gpu == before_gpu) deferred_gpu += gpu_bytes;
  }
}
bool PlaybackCache::Impl::make_room(std::uint64_t ram, std::uint64_t gpu, const PlaybackFrameKey* admitting, bool stale_only) {
  if (ram > metrics.ram_limit || gpu > metrics.gpu_limit) return false;
  // Retention follows the playhead: the frames needed soonest by playback win.
  // Admitting a frame (or scratch for the range being built nearest the playhead)
  // may replace completed coverage only when that coverage is farther away;
  // otherwise completed frames stay and admission reports a partial cache.
  std::shared_ptr<PlaybackSession> owner;
  double limit{};
  if (admitting) {
    if ((owner = admitting->session.lock()) && PlaybackCache::instance().valid(*admitting))
      limit = playback_distance(*owner, admitting->frame);
    else owner.reset();
  } else {
    for (const auto& [id, weak] : sessions) if (auto session = weak.lock(); session && (session->building || session->rendering)) {
      const auto distance = playback_distance(*session, session->range_first);
      if (!owner || distance < limit) { owner = std::move(session); limit = distance; }
    }
  }
  // Without a known playback range, frames behind the playhead may be the start of
  // the next playthrough: keep completed coverage rather than erase the trail.
  if (owner && owner->playback_first > owner->playback_last) owner.reset();
  // Releases the owning render thread or the release thread defer still count as
  // made room; they are freed soon instead of blocking a nearer frame's admission.
  std::uint64_t deferred_ram{release.ram()}, deferred_gpu{release.gpu()};
  const auto used_ram = [&] { return metrics.ram - std::min(metrics.ram, deferred_ram); };
  const auto used_gpu = [&] { return metrics.gpu - std::min(metrics.gpu, deferred_gpu); };
  while (used_ram() + ram > metrics.ram_limit || used_gpu() + gpu > metrics.gpu_limit) {
    const bool gpu_pressure = used_gpu() + gpu > metrics.gpu_limit;
    auto victim = entries.end();
    bool victim_complete{};
    double victim_distance{};
    for (auto candidate = entries.begin(); candidate != entries.end(); ++candidate) {
      const auto kind = candidate->second.value->kind;
      if (gpu_pressure && kind != PlaybackCacheKind::frame && kind != PlaybackCacheKind::effect && !candidate->second.gpu) continue;
      const auto& frame = candidate->second.value->frame;
      bool complete_coverage{};
      double distance = std::numeric_limits<double>::infinity(); // stale sessions go first
      // Keep completed coverage for the active view until there is a retained
      // RAM or disk copy. Otherwise Full Frames becomes a short, perpetually
      // erasing trail even for trivial scenes. A rendered image whose pixels the
      // RAM tier (key + ":decoded") or disk still holds is only a GPU copy.
      const auto& key = candidate->first;
      const bool decoded = kind == PlaybackCacheKind::pixels && key.ends_with(":decoded");
      const auto image_key = decoded ? key.substr(0, key.size() - 8) : key;
      const auto kept = [&](const std::string& image) { return disk.contains(image) || entries.contains(image + ":decoded"); };
      const bool gpu_copy = (kind == PlaybackCacheKind::frame || kind == PlaybackCacheKind::effect) && kept(key);
      if (const auto session = frame.session.lock(); session && PlaybackCache::instance().valid(frame)) {
        if (stale_only) continue;
        distance = playback_distance(*session, frame.frame);
        const auto complete = ready.find(frame.key(PlaybackCacheKind::frame, session->view));
        if (complete != ready.end() && complete->second.complete) {
          const auto required = [&](const std::string& image) {
            return std::ranges::find(complete->second.required, image) != complete->second.required.end();
          };
          if (kind == PlaybackCacheKind::scene &&
              (complete->second.required.empty() || std::ranges::any_of(complete->second.required,
                  [&](const auto& image) { return !kept(image); }))) complete_coverage = true;
          if ((kind == PlaybackCacheKind::frame || kind == PlaybackCacheKind::effect) && !gpu_copy && required(key)) complete_coverage = true;
          if (decoded && !disk.contains(image_key) && required(image_key)) complete_coverage = true;
        }
        if (complete_coverage && (session != owner || distance <= limit)) continue;
        // Frames playback reaches before the one being admitted stay, finished or
        // not: a farther frame must not punch a gap into the run from the playhead.
        // A GPU copy backed by RAM or disk may still go; its pixels stay cached.
        if (admitting && session == owner && distance <= limit && !gpu_copy) continue;
      }
      // Incomplete work before completed coverage, farthest from the playhead
      // first, then least recently used.
      if (victim == entries.end() || (complete_coverage != victim_complete ? !complete_coverage :
          distance != victim_distance ? distance > victim_distance : candidate->second.use < victim->second.use)) {
        victim = candidate; victim_complete = complete_coverage; victim_distance = distance;
      }
    }
    if (victim == entries.end()) return false;
    const auto before_ram = metrics.ram, before_gpu = metrics.gpu;
    const auto victim_ram = victim->second.ram_bytes, victim_gpu = victim->second.gpu_bytes;
    const auto value = victim->second.value;
    const auto frame_prefix = value->frame.key(PlaybackCacheKind::frame);
    const auto scene_key = value->kind == PlaybackCacheKind::frame && victim->first.starts_with(frame_prefix)
        ? value->frame.key(PlaybackCacheKind::scene, victim->first.substr(frame_prefix.size())) : std::string{};
    entries.erase(victim); ++metrics.evictions; ++metrics.revision;
    if (!scene_key.empty()) entries.erase(scene_key);
    // GPU releases are drained by their owning context: count the victim as
    // pending release instead of emptying the entire cache while waiting for it.
    if (!victim_ram && !victim_gpu && metrics.ram == before_ram && metrics.gpu == before_gpu) return false;
    if (metrics.ram == before_ram) deferred_ram += victim_ram;
    if (metrics.gpu == before_gpu) deferred_gpu += victim_gpu;
  }
  return true;
}
std::shared_ptr<void> PlaybackCache::Impl::account(std::vector<PlaybackAllocation> costs, bool scratch,
    const PlaybackFrameKey* admitting, bool required_source) {
  std::uint64_t ram{}, gpu{};
  std::unordered_set<const void*> seen;
  std::erase_if(costs, [&](const auto& cost) { return !cost.bytes || !seen.insert(cost.identity).second; });
  const auto refused = [&]() -> std::shared_ptr<void> {
    if (admitting) PlaybackCache::instance().note_budget_limited(*admitting, ram, gpu);
    return {};
  };
  for (;;) {
    ram = gpu = 0;
    for (const auto& cost : costs) if (!ledger.contains(cost.identity)) (cost.gpu ? gpu : ram) += cost.bytes;
    if (!make_room(ram, gpu, admitting) && !required_source) return refused();
    std::uint64_t next_ram{}, next_gpu{};
    for (const auto& cost : costs) if (!ledger.contains(cost.identity)) (cost.gpu ? next_gpu : next_ram) += cost.bytes;
    if (next_ram == ram && next_gpu == gpu) break;
  }
  if (!required_source && ram > metrics.ram_limit - std::min(metrics.ram, metrics.ram_limit))
    return refused(); // Pinned/queued victims have not returned their RAM yet.
  for (const auto& cost : costs) {
    auto& item = ledger[cost.identity];
    if (!item.references++) { item.bytes = cost.bytes; item.gpu = cost.gpu;
      (item.gpu ? metrics.gpu : metrics.ram) += item.bytes; }
  }
  if (scratch) { metrics.scratch += ram; metrics.peak_scratch = std::max(metrics.peak_scratch, metrics.scratch); }
  metrics.peak_ram = std::max(metrics.peak_ram, metrics.ram);
  metrics.peak_gpu = std::max(metrics.peak_gpu, metrics.gpu);
  return std::shared_ptr<void>(new char, [this, costs = std::move(costs), scratch, ram](void* p) {
    std::lock_guard lock(mutex);
    for (const auto& cost : costs) {
      auto found = ledger.find(cost.identity);
      if (found != ledger.end() && !--found->second.references) {
        (found->second.gpu ? metrics.gpu : metrics.ram) -= found->second.bytes; ledger.erase(found);
      }
    }
    if (scratch) metrics.scratch -= ram;
    delete static_cast<char*>(p);
  });
}
PlaybackCachePreferences PlaybackCache::preferences() const { std::lock_guard lock(impl_->mutex); return impl_->preferences; }
PlaybackCacheMetrics PlaybackCache::metrics() const { std::lock_guard lock(impl_->mutex); return impl_->metrics; }
std::vector<PlaybackLocationUsage> PlaybackCache::locations() const { std::lock_guard lock(impl_->mutex); return impl_->usage; }
unsigned PlaybackCache::worker_limit() const { return impl_->metrics.worker_limit; }
PlaybackValue PlaybackCache::find(const std::string& key, const PlaybackFrameKey& frame, bool count) {
  std::lock_guard lock(impl_->mutex);
  if (!valid(frame)) return {};
  const auto found = impl_->entries.find(key);
  if (found == impl_->entries.end()) { if (count) ++impl_->metrics.misses; return {}; }
  found->second.use = ++impl_->sequence;
  if (count) {
    ++impl_->metrics.hits;
    if (found->second.value->kind == PlaybackCacheKind::scene) ++impl_->metrics.scene_hits;
    if (found->second.value->kind == PlaybackCacheKind::frame) ++impl_->metrics.frame_hits;
  }
  return found->second.value;
}
PlaybackValue PlaybackCache::retain(std::string key, const PlaybackFrameKey& frame, PlaybackCacheKind kind,
    std::shared_ptr<const void> payload, std::vector<PlaybackAllocation> costs, bool replace) {
  std::lock_guard lock(impl_->mutex);
  if (!payload || !valid(frame)) { ++impl_->metrics.rejected; return {}; }
  const bool new_backing = kind == PlaybackCacheKind::pixels && !impl_->entries.contains(key) &&
      !(key.ends_with(":decoded") && impl_->disk.contains(key.substr(0, key.size() - 8)));
  if (!replace) { if (auto existing = find(key, frame, false)) return existing; }
  else impl_->entries.erase(key);
  const bool gpu = std::ranges::any_of(costs, &PlaybackAllocation::gpu);
  std::uint64_t ram_bytes{}, gpu_bytes{};
  for (const auto& cost : costs) (cost.gpu ? gpu_bytes : ram_bytes) += cost.bytes;
  auto metadata = std::make_shared<char>();
  costs.push_back({metadata.get(), sizeof(PlaybackCacheValue) + key.capacity() + frame.evaluation.capacity() + 256, false});
  auto accounting = impl_->account(std::move(costs), false, &frame);
  if (!accounting) return {};
  struct Charge { std::shared_ptr<char> identity; std::shared_ptr<void> resources; };
  accounting = std::make_shared<Charge>(Charge{std::move(metadata), std::move(accounting)});
  auto published = frame; published.range_ticket = 0;
  auto value = std::make_shared<PlaybackCacheValue>(PlaybackCacheValue{std::move(payload), std::move(accounting), std::move(published), kind});
  impl_->entries.emplace(std::move(key), Impl::Entry{value, ++impl_->sequence, gpu, ram_bytes, gpu_bytes});
  // A range that was still filling a view the canvas left may retain for it after the sweep.
  impl_->left_views_pending = true;
  if (new_backing) ++impl_->metrics.backing_revision;
  ++impl_->metrics.revision;
  return value;
}
void PlaybackCache::discard(const std::string& key, const PlaybackFrameKey& frame) {
  std::lock_guard lock(impl_->mutex);
  if (!valid(frame)) return;
  impl_->entries.erase(key); ++impl_->metrics.revision;
  // Its disk record would otherwise answer the key with the discarded pixels.
  if (const auto record = impl_->disk.find(key); record != impl_->disk.end()) {
    const auto cost = record->first.capacity() + record->second.file.native().size() * sizeof(std::filesystem::path::value_type) + 256;
    impl_->disk_metadata -= std::min(impl_->disk_metadata, cost); impl_->disk.erase(record);
  }
}
namespace {
struct Reservation { std::shared_ptr<char> identity; std::shared_ptr<void> accounting; };
}
std::shared_ptr<void> PlaybackCache::reserve(std::uint64_t bytes, bool scratch, bool gpu, bool required_source) {
  std::lock_guard lock(impl_->mutex);
  auto identity = std::make_shared<char>();
  auto accounting = impl_->account({{identity.get(), bytes, gpu}}, scratch, nullptr, required_source);
  if (!accounting) return {};
  return std::make_shared<Reservation>(Reservation{std::move(identity), std::move(accounting)});
}
std::shared_ptr<void> PlaybackCache::reserve_if_free(std::uint64_t bytes, bool gpu) {
  std::lock_guard lock(impl_->mutex);
  const auto& m = impl_->metrics;
  const auto fits = [&] { return gpu ? m.gpu + bytes <= m.gpu_limit : m.ram + bytes <= m.ram_limit; };
  // Entries of stale sessions, views or publications may go for it; nothing still valid.
  if (!fits() && !(impl_->make_room(gpu ? 0 : bytes, gpu ? bytes : 0, nullptr, true) && fits())) return {};
  auto identity = std::make_shared<char>();
  auto accounting = impl_->account({{identity.get(), bytes, gpu}}, !gpu, nullptr);  // fits: nothing is evicted
  if (!accounting) return {};
  return std::make_shared<Reservation>(Reservation{std::move(identity), std::move(accounting)});
}
void PlaybackCache::register_session(const std::shared_ptr<PlaybackSession>& session) {
  std::lock_guard lock(impl_->mutex); impl_->sessions[session->id] = session;
}
void PlaybackCache::cancel_range(const std::shared_ptr<PlaybackSession>& session) {
  std::lock_guard lock(impl_->mutex);
  ++session->range_generation; session->building = false; session->rendering = false;
  session->idle_suspended = true; ++impl_->metrics.revision;
  session->range_stop.request_stop(); session->timing.reset();
}
PlaybackFrameKey PlaybackCache::begin_range(PlaybackFrameKey frame, std::int32_t first, std::int32_t last) {
  std::lock_guard lock(impl_->mutex);
  if (!valid(frame) || first > last) return {};
  const auto session = frame.session.lock();
  session->range_stop.request_stop(); session->range_stop = std::stop_source{};
  frame.range_ticket = ++session->range_generation;
  session->range = frame; session->range_first = first; session->range_last = last;
  session->timing.begin();
  session->building = true; session->rendering = true; session->idle_suspended = false;
  session->budget_limited = false; session->completed = 0; session->rendered = 0;
  session->retry_ram = 0; session->retry_gpu = 0;
  session->requested = std::uint64_t(std::int64_t(last) - first) + 1;
  ++impl_->metrics.revision;
  // The fill starts at `origin` (the frame the range was requested at) when it lies in the range.
  interaction_trace("CACHE_RANGE", "first=%d last=%d origin=%.2f quality=%d", first, last, frame.frame, int(frame.quality));
  return frame;
}
void PlaybackCache::finish_building(const PlaybackFrameKey& frame, bool empty) {
  std::lock_guard lock(impl_->mutex);
  const auto session = frame.session.lock();
  if (!session || !frame.range_ticket || !valid(frame)) return;
  session->building = false;
  if (empty) session->rendering = false;
  ++impl_->metrics.revision;
}
void PlaybackCache::note_completed(const PlaybackFrameKey& frame, std::uint64_t frames) {
  std::lock_guard lock(impl_->mutex);
  const auto session = frame.session.lock();
  if (session && frame.range_ticket && valid(frame)) { session->completed += frames; ++impl_->metrics.revision; }
}
void PlaybackCache::note_budget_limited(const PlaybackFrameKey& frame, std::uint64_t ram, std::uint64_t gpu) {
  std::lock_guard lock(impl_->mutex);
  const auto session = frame.session.lock();
  if (!session || !valid(frame)) return;
  session->budget_limited = true; session->retry_ram = std::max(session->retry_ram.load(), ram);
  session->retry_gpu = std::max(session->retry_gpu.load(), gpu); ++impl_->metrics.revision;
}
std::stop_token PlaybackCache::range_stop_token(const PlaybackFrameKey& frame) const {
  std::lock_guard lock(impl_->mutex);
  const auto session = frame.session.lock();
  if (session && frame.range_ticket && valid(frame)) return session->range_stop.get_token();
  std::stop_source stopped; stopped.request_stop(); return stopped.get_token();
}
void PlaybackCache::invalidate(const std::shared_ptr<PlaybackSession>& session, bool source_changed) {
  std::lock_guard lock(impl_->mutex);
  ++session->publication; ++session->range_generation;
  session->range_stop.request_stop();
  if (source_changed) ++session->source;
  session->building = false; session->rendering = false; session->idle_suspended = false;
  session->budget_limited = false; session->completed = 0; session->requested = 0; session->rendered = 0;
  session->retry_ram = 0; session->retry_gpu = 0;
  session->range = {}; session->timing.reset(); session->carried.clear();
  // An edit invalidates from its own evaluation: the release thread frees the dropped frames.
  impl_->retire_session(session->id);
  std::erase_if(impl_->ready, [&](const auto& e) { return e.second.frame.session_id == session->id; });
  ++impl_->metrics.revision;
}
void PlaybackCache::clear(std::uint64_t id) {
  std::lock_guard lock(impl_->mutex);
  for (const auto& [session_id, weak] : impl_->sessions)
    if (!id || session_id == id) if (auto session = weak.lock()) {
      ++session->storage; invalidate(session); session->idle_suspended = true;
    }
  impl_->release.flush();  // Clear returns with the memory freed, also what earlier edits left queued
  if (!id) { impl_->held_burst_gpu = 0; impl_->held_burst_readings = 0; }
}
void PlaybackCache::close_session(std::uint64_t id) {
  std::lock_guard lock(impl_->mutex);
  std::erase_if(impl_->entries, [&](const auto& e) { return e.second.value->frame.session_id == id; });
  std::erase_if(impl_->ready, [&](const auto& e) { return e.second.frame.session_id == id; });
  impl_->sessions.erase(id); ++impl_->metrics.revision;
}
void PlaybackCache::set_mode(PlaybackCacheMode mode) {
  std::lock_guard lock(impl_->mutex);
  if (impl_->preferences.mode == mode) return;
  impl_->preferences.mode = mode; clear(); ++impl_->disk_generation;
  for (const auto& [id, weak] : impl_->sessions) if (auto session = weak.lock()) session->idle_suspended = false;
}
void PlaybackCache::set_resolution(PlaybackCacheResolution resolution) {
  std::lock_guard lock(impl_->mutex);
  if (impl_->preferences.resolution == resolution) return;
  impl_->preferences.resolution = resolution; clear(); ++impl_->disk_generation;
  for (const auto& [id, weak] : impl_->sessions) if (auto session = weak.lock()) session->idle_suspended = false;
}
void PlaybackCache::set_high_quality(bool enabled) {
  std::lock_guard lock(impl_->mutex);
  if (impl_->preferences.high_quality == enabled) return;
  impl_->preferences.high_quality = enabled; clear(); ++impl_->disk_generation;
  for (const auto& [id, weak] : impl_->sessions) if (auto session = weak.lock()) session->idle_suspended = false;
}
std::uint64_t PlaybackCache::unbacked_gpu() const {
  std::lock_guard lock(impl_->mutex);
  std::uint64_t bytes{};
  for (const auto& [key, entry] : impl_->entries) {
    const auto kind = entry.value->kind;
    if (entry.gpu_bytes && (kind == PlaybackCacheKind::frame || kind == PlaybackCacheKind::effect) &&
        !impl_->disk.contains(key) && !impl_->entries.contains(key + ":decoded")) bytes += entry.gpu_bytes;
  }
  return bytes;
}
std::uint8_t PlaybackCache::quality() const {
  std::lock_guard lock(impl_->mutex);
  return impl_->preferences.high_quality ? 2 : 0; // EvaluationQuality::final : interactive
}
void PlaybackCache::set_view(const PlaybackFrameKey& frame, std::string view) {
  std::lock_guard lock(impl_->mutex);
  if (auto session = frame.session.lock()) {
    // No view (a layout resize settling, an overlay preview) shows nothing new, as in
    // note_view: it neither retires the range nor replaces the view the range fills.
    // Hiding the timeline resizes the canvas; an Output-resolution range must keep filling.
    const bool shown = !view.empty();
    const auto& filled = shown ? view : session->view;
    if (shown && !session->view.empty() && session->view != view) session->timing.reset();
    // A fitted canvas changes evaluation scale when the timeline is collapsed.
    // Retire its old range ticket so idle filling can start for the resized view.
    // Output-resolution frames do not depend on the zoom: the range keeps filling.
    if ((session->building || session->rendering) &&
        (session->range.evaluation != frame.evaluation ||
         (shown && session->range.view_scale != frame.view_scale && !playback_output_view(view)) ||
         (shown && !session->view.empty() && session->view != view))) {
      cancel_range(session); session->idle_suspended = false;
    }
    // A range builds forward from where it started. When the playhead moves to
    // an uncached frame outside it, retire it so filling restarts at the playhead.
    if ((session->building || session->rendering) &&
        (frame.frame < session->range_first || frame.frame >= double(session->range_last) + 1)) {
      auto probe = session->range; probe.frame = frame.frame;
      const auto state = impl_->coverage(coverage_scene_key(probe, filled), probe.key(PlaybackCacheKind::frame, filled));
      if (state != PlaybackCoverage::resident && state != PlaybackCoverage::disk) {
        cancel_range(session); session->idle_suspended = false;
      }
    }
    if (session->current.frame != frame.frame || (shown && session->view != view) ||
        session->current.view_scale != frame.view_scale)
      session->idle_suspended = false;
    impl_->note_view(session->id, view, frame.view_scale);
    if (shown) session->view = std::move(view);
    session->current = frame;
  }
}
void PlaybackCache::set_playback_range(const std::shared_ptr<PlaybackSession>& session, std::int32_t first, std::int32_t last) {
  std::lock_guard lock(impl_->mutex);
  if (session && (session->playback_first != first || session->playback_last != last)) { session->timing.reset(); if (session->building || session->rendering) session->timing.begin(); }
  if (session) { session->playback_first = first; session->playback_last = last; }
}
PlaybackFrameKey PlaybackCache::current_context(const PlaybackFrameKey& frame) const {
  std::lock_guard lock(impl_->mutex);
  const auto session = frame.session.lock();
  return session && valid(session->current) ? session->current : frame;
}
void PlaybackCache::prefetch(const PlaybackFrameKey& frame, const std::string& view) {
  std::vector<std::pair<std::string, PlaybackFrameKey>> requests;
  {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->preferences.disk_enabled || !valid(frame) || view.empty()) return;
    // Stream disk-only frames into the RAM tier ahead of the playhead (a second
    // at 48 fps) so playback never waits on a read; two behind help scrubbing back.
    for (int offset = -2; offset <= 48; ++offset) {
      if (!offset) continue;
      auto next = frame; next.frame += offset;
      const auto found = impl_->ready.find(next.key(PlaybackCacheKind::frame, view));
      if (found == impl_->ready.end()) continue;
      for (const auto& key : found->second.required)
        if (!impl_->entries.contains(key) && !impl_->entries.contains(key + ":decoded") && impl_->disk.contains(key)) requests.emplace_back(key, next);
    }
  }
  for (const auto& [key, next] : requests) request_pixels(key, next);
}
std::string PlaybackCache::view(const PlaybackFrameKey& frame) const {
  std::lock_guard lock(impl_->mutex);
  if (auto session = frame.session.lock()) return session->view;
  return {};
}
PlaybackCoverage PlaybackCache::Impl::coverage(const std::string& scene_key, const std::string& frame_key) const {
  const auto scene = entries.contains(scene_key);
  const auto found = ready.find(frame_key);
  if (found != ready.end() && found->second.complete) {
    bool resident = true, on_disk = true;
    for (std::size_t i = 0; i < found->second.required.size(); ++i) {
      const auto& key = found->second.required[i];
      // The RAM tier uploads on use, so its copy plays like a resident image.
      const bool live = !found->second.resident[i].expired() || entries.contains(key) || entries.contains(key + ":decoded");
      resident &= live; on_disk &= live || disk.contains(key);
      if (!on_disk) break; // A missing dependency rules out both rendered tiers.
    }
    if (resident && scene) return PlaybackCoverage::resident;
    if (on_disk && !found->second.required.empty()) return PlaybackCoverage::disk;
  }
  // A changed camera/viewport can keep vector coverage while its full-frame
  // images are rebuilt. Dotted coverage never promises a ready image hit.
  return scene ? PlaybackCoverage::vectors : PlaybackCoverage::missing;
}
PlaybackCoverage PlaybackCache::coverage(const PlaybackFrameKey& context, double sample) const {
  std::lock_guard lock(impl_->mutex);
  auto frame = context; frame.frame = sample;
  if (!valid(frame)) return PlaybackCoverage::missing;
  const auto shown = view(frame);
  return impl_->coverage(coverage_scene_key(frame, shown), frame.key(PlaybackCacheKind::frame, shown));
}
void PlaybackCache::Impl::collect_ready() {
  std::erase_if(ready, [&](const auto& item) {
    const auto& value = item.second;
    if (!PlaybackCache::instance().valid(value.frame)) return true;
    if (entries.contains(value.frame.key(PlaybackCacheKind::scene))) return false;
    return std::ranges::none_of(value.required, [&](const auto& key) {
      return entries.contains(key) || entries.contains(key + ":decoded") || disk.contains(key);
    });
  });
}
std::vector<PlaybackCoverageRun> PlaybackCache::coverage_runs(const PlaybackFrameKey& context, std::int32_t first, std::int32_t last) const {
  std::lock_guard lock(impl_->mutex);
  if (!valid(context)) return {};
  constexpr PlaybackCoverage states[]{PlaybackCoverage::missing, PlaybackCoverage::previous_view,
      PlaybackCoverage::simulation, PlaybackCoverage::vectors, PlaybackCoverage::disk, PlaybackCoverage::resident};
  struct Edge { std::int64_t frame; int rank, delta; };
  std::vector<Edge> edges;
  // Scene and readiness records often cover the same frame or held interval.
  // Reuse invariant key material and resolve each canonical frame once while
  // holding the cache lock; no coverage state survives this query.
  const auto shown = view(context);
  const bool output = playback_output_view(shown);
  const auto prefix = playback_frame_key_prefix(context, output);
  const auto scene_suffix = frame_key_suffix(context.quality, PlaybackCacheKind::scene, output ? shown : std::string{});
  const auto ready_suffix = frame_key_suffix(context.quality, PlaybackCacheKind::frame, shown);
  auto sample = context;
  std::unordered_map<std::uint64_t, PlaybackCoverage> sampled;
  const auto coverage_at = [&](double frame) {
    sample.frame = frame;
    const auto canonical = std::bit_cast<std::uint64_t>(sample.span().first);
    const auto [found, inserted] = sampled.try_emplace(canonical, PlaybackCoverage::missing);
    if (inserted && valid(sample)) {
      const auto key = prefix + std::to_string(canonical);
      found->second = impl_->coverage(key + scene_suffix, key + ready_suffix);
    }
    return found->second;
  };
  const auto append = [&](const PlaybackFrameKey& f, const std::string* scene_key, std::optional<PlaybackCoverage> kept = {}) {
    if (f.session_id == context.session_id && f.source == context.source && f.storage == context.storage &&
        f.evaluation == context.evaluation && f.quality == context.quality && valid(f)) {
      const auto span = f.span(); const auto a = std::max(double(first), span.first), b = std::min(double(last), span.last);
      if (a > b || std::floor(a) != a || std::floor(b) != b) return;
      // Previous-scale vectors remain retained, but must not satisfy a current
      // render lookup or obscure stronger coverage as the new view fills.
      // Only a matching previous-view scene needs a canonical-key check. Building
      // that key for every retained scene made a timeline repaint scan/serialize
      // unrelated Preview and motion-path cache identities on every presentation.
      const auto state = output || f.view_scale == context.view_scale ? (kept ? *kept : coverage_at(a)) :
          scene_key && *scene_key == f.key(PlaybackCacheKind::scene)
              ? PlaybackCoverage::previous_view : PlaybackCoverage::missing;
      if (state == PlaybackCoverage::missing) return;
      const int rank = int(std::find(std::begin(states), std::end(states), state) - std::begin(states));
      edges.push_back({static_cast<std::int64_t>(a), rank, 1});
      edges.push_back({static_cast<std::int64_t>(b) + 1, rank, -1});
    }
  };
  for (const auto& [key, entry] : impl_->entries) if (entry.value->kind == PlaybackCacheKind::scene)
    append(entry.value->frame, &key);
  for (const auto& [key, ready] : impl_->ready) append(ready.frame, nullptr);
  // Kept particle images of the shown view: their frames render again without replaying.
  const auto shown_effects = frame_key_suffix(context.quality, PlaybackCacheKind::effect, shown + ":");
  for (const auto& [key, entry] : impl_->entries)
    if (entry.value->kind == PlaybackCacheKind::effect && key.find(shown_effects) != std::string::npos &&
        key.find(":" + std::string(kPlaybackCheckedAddress)) != std::string::npos)
      append(entry.value->frame, nullptr, PlaybackCoverage::simulation);
  std::ranges::sort(edges, {}, &Edge::frame);
  std::vector<PlaybackCoverageRun> runs;
  int counts[std::size(states)]{}; std::int64_t start = first;
  for (const auto& edge : edges) {
    int rank = int(std::size(states)) - 1; while (rank && !counts[rank]) --rank;
    if (rank && edge.frame > start) {
      const auto end = static_cast<std::int32_t>(edge.frame - 1);
      if (!runs.empty() && std::int64_t(runs.back().last) + 1 == start && runs.back().state == states[rank]) runs.back().last = end;
      else runs.push_back({static_cast<std::int32_t>(start), end, states[rank]});
    }
    counts[edge.rank] += edge.delta; start = edge.frame;
  }
  return runs;
}
void PlaybackCache::mark_rendered(const PlaybackFrameKey& frame, std::string view,
    std::vector<std::string> required, bool full, bool complete) {
  std::lock_guard lock(impl_->mutex);
  if (!valid(frame)) return;
  const auto key = frame.key(PlaybackCacheKind::frame, view);
  // Overlay/selection presentations can publish the same retained frame again.
  // Keep its readiness and coverage revision when neither content nor residency
  // changed; range jobs still perform their completion bookkeeping below.
  // A copy that is gone matches a key that still has none: a frame played from
  // the RAM tier (no GPU copy to track) must not bump the revision every frame.
  if (!frame.range_ticket) if (const auto it = impl_->ready.find(key); it != impl_->ready.end()) {
    const auto& previous = it->second;
    const auto same_residency = [&] {
      for (std::size_t i = 0; i < previous.required.size(); ++i) {
        const auto found = impl_->entries.find(previous.required[i]);
        const auto* current = found == impl_->entries.end() ? nullptr : found->second.value.get();
        if (previous.resident[i].lock().get() != current) return false;
      }
      return true;
    };
    if (valid(previous.frame) && previous.full == full && previous.complete == complete && previous.required == required &&
        same_residency()) return;
  }
  // Output claims and completion publish the same attempt; count it only once.
  const auto previous = impl_->ready.find(key);
  const bool first_attempt = previous == impl_->ready.end() || previous->second.attempt != frame.range_ticket;
  impl_->collect_ready();
  std::uint64_t bytes = sizeof(Impl::Ready) + frame.evaluation.capacity() + view.capacity() + 256;
  for (const auto& entry : required) bytes += entry.capacity() + sizeof(std::string) + sizeof(std::weak_ptr<const PlaybackCacheValue>);
  auto accounting = reserve(bytes, false);
  if (!accounting) return;
  std::vector<std::weak_ptr<const PlaybackCacheValue>> resident;
  for (const auto& entry : required) resident.push_back(find(entry, frame, false));
  auto published = frame; published.range_ticket = 0;
  impl_->ready[key] = {published, std::move(required), std::move(resident), std::move(accounting), full, complete, frame.range_ticket};
  // An incomplete render is retried by a later range. Only a failed admission
  // (reported where it happens) means the budget is exhausted and stops filling.
  if (frame.range_ticket && first_attempt) if (auto session = frame.session.lock()) {
    const auto span = frame.span();
    session->rendered += std::uint64_t(std::max(0.0,
        std::min(span.last, double(session->range_last)) - std::max(span.first, double(session->range_first)) + 1));
  }
  ++impl_->metrics.revision;
}
PlaybackValue PlaybackCache::next_unrendered(const PlaybackFrameKey& frame, const std::string& view, bool renders_in_flight) {
  std::lock_guard lock(impl_->mutex);
  // The displayed scene may predate a clear, mode or quality change (an unchanged
  // frame is not republished). Its session's range and each candidate carry the
  // current identity, so only the session is taken from it.
  const auto session = frame.session.lock();
  if (!session || impl_->preferences.mode == PlaybackCacheMode::off) return {};
  // Output-resolution frames render from a scene of any view scale (the scene only
  // seeds the zoom-independent interaction snapshot), so zooming never re-evaluates.
  const bool output = playback_output_view(view);
  if (!session->rendering || session->idle_suspended || !valid(session->range) ||
      session->range.evaluation != frame.evaluation || (!output && session->range.view_scale != frame.view_scale)) return {};
  // Warm forward from where the range started (the playhead then, else its first
  // frame), wrapping within the range. Ordered history (Datamosh, particle
  // simulations) advances one step per frame from its latest checkpoint. Playback
  // outrunning the fill must not reorder it: chasing the playhead would replay
  // the whole gap for every frame it renders.
  const double first = session->range_first, span = double(session->range_last) - first + 1;
  const double origin = session->range.frame >= first && session->range.frame < first + span ? session->range.frame : first;
  const auto order = [&](double value) { return value >= origin ? value - origin : value - origin + span; };
  // Render frames never attempted, and frames whose render was incomplete or whose
  // retained images were evicted. Once per range: a frame that keeps failing is
  // retried by the next range request instead of spinning within this one.
  const auto needs_render = [&](const std::string& scene_key, const std::string& frame_key) {
    const auto found = impl_->ready.find(frame_key);
    if (found == impl_->ready.end()) return true;
    if (found->second.attempt == session->range_generation) return false;
    const auto state = impl_->coverage(scene_key, frame_key);
    return state != PlaybackCoverage::resident && state != PlaybackCoverage::disk;
  };
  PlaybackValue next;
  for (const auto& [key, entry] : impl_->entries) {
    const auto& candidate = entry.value->frame;
    if (entry.value->kind == PlaybackCacheKind::scene && key == candidate.key(PlaybackCacheKind::scene) && candidate.session_id == frame.session_id &&
        valid(candidate) && candidate.source == frame.source && candidate.evaluation == frame.evaluation &&
        (output || candidate.view_scale == frame.view_scale) &&
        candidate.quality == session->range.quality && candidate.span().last >= session->range_first && candidate.span().first <= session->range_last &&
        needs_render(coverage_scene_key(candidate, view), candidate.key(PlaybackCacheKind::frame, view)) &&
        (!next || order(candidate.frame) < order(next->frame.frame))) next = entry.value;
  }
  if (next) {
    auto admitted = std::make_shared<PlaybackCacheValue>(*next);
    admitted->frame.range_ticket = session->range_generation;
    return admitted;
  }
  if (!session->building && !renders_in_flight) { session->timing.finish(*this, *session); session->rendering = false; ++impl_->metrics.revision; }
  return {};
}
void PlaybackCache::enqueue(std::function<void()> job, bool foreground) {
  { std::lock_guard lock(impl_->queue_mutex); (foreground ? impl_->urgent : impl_->background).push_back(std::move(job)); }
  impl_->wake.notify_one();
}
void PlaybackCache::set_foreground_busy(bool value) {
  if (value) ++impl_->foreground; else if (impl_->foreground) --impl_->foreground;
  if (impl_->foreground) return;
  // Every evaluation ends here. With no job queued, the end of foreground work changes
  // nothing for a waiting worker: waking all of them (one per core) only to find the
  // queues empty costs more than the evaluation on a many-core machine. A later job
  // wakes its worker through enqueue().
  bool queued = false;
  {
    std::lock_guard lock(impl_->queue_mutex);
    queued = !impl_->urgent.empty() || !impl_->background.empty();
  }
  if (queued) impl_->wake.notify_all();
}
void PlaybackCache::note_interaction(std::chrono::milliseconds settle) {
  // Only background jobs wait for the settle: without one, no worker reads the new time.
  bool queued = false;
  {
    std::lock_guard lock(impl_->queue_mutex);
    impl_->resume_background = std::chrono::steady_clock::now() + settle;
    queued = !impl_->background.empty();
  }
  if (queued) impl_->wake.notify_all();  // waiting workers wait for the new resume time
}
bool PlaybackCache::foreground_busy() const { return impl_->foreground != 0; }
void PlaybackCache::note_fill(PlaybackFillEvent event) {
  std::lock_guard lock(impl_->mutex); ++impl_->metrics.fill[std::size_t(event)];
}
void PlaybackCache::note_readback(std::uint64_t bytes) {
  std::lock_guard lock(impl_->mutex); ++impl_->metrics.readbacks; impl_->metrics.readback_bytes += bytes;
}
} // namespace vecto::core
