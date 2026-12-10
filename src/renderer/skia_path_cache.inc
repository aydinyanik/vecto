// Included inside renderer::detail; cache ownership and eviction stay on the
// submitting thread. Only independent CPU path conversion uses shared workers.
constexpr std::size_t kPathWorkLanes = 16;
using PathRecency = std::list<const core::CanonicalPath*>;
struct PathCacheState;
PathCacheState& path_cache_state();
struct CachedPath final {
  ReusableSkPath value;
  PathRecency::iterator position;
  std::uint64_t last_frame{};
  bool preparing{};
  std::size_t lane{next_path_lane()};
  static std::size_t next_path_lane();
};
using PathCache = std::unordered_map<const core::CanonicalPath*, CachedPath>;
struct PathCacheState final {
  PathCache entries;
  PathRecency recency;
  std::uint64_t frame{};
  std::size_t next_lane{};
};
PathCacheState& path_cache_state() { return render_caches().get<PathCacheState>(); }
std::size_t CachedPath::next_path_lane() { return path_cache_state().next_lane++ % kPathWorkLanes; }
PathCache& path_cache() { return path_cache_state().entries; }
PathRecency& path_recency() { return path_cache_state().recency; }
std::uint64_t path_cache_frame() { return path_cache_state().frame; }
void begin_path_cache_frame() { ++path_cache_state().frame; }
void rebuild_path(ReusableSkPath& entry,
                  const std::shared_ptr<const core::CanonicalPath>& source,
                  bool inserted) {
  // Release the old snapshot first so the builder uniquely owns its arrays.
  entry.path = SkPath{};
  update_sk_path(entry.builder, *source);
  entry.builder.setIsVolatile(!inserted);
  entry.path = entry.builder.snapshot();
  // Ganesh needs this lazy path property; compute it with the path's CPU work.
  (void)entry.path.isConvex();
  entry.owner = source;
  entry.element_count = source->elements.size();
  entry.seeded = true;
}
CachedPath& acquire_cached_path(
    const std::shared_ptr<const core::CanonicalPath>& source,
    SceneDrawMetrics& metrics, bool& rebuild, bool& inserted) {
  auto& cache = path_cache();
  auto& recency = path_recency();
  // Weak ownership validates raw-address reuse without retaining old geometry.
  constexpr std::size_t kMaximumCachedPaths = 16384;
  rebuild = inserted = false;
  auto entry = cache.find(source.get());
  if (entry != cache.end()) {
    if (const auto retained = entry->second.value.owner.lock(); retained == source) {
      entry->second.last_frame = path_cache_frame();
      recency.splice(recency.begin(), recency, entry->second.position);
      return entry->second;
    }
  }
  if (entry == cache.end()) {
    // Probe a bounded LRU neighborhood, retaining dead builders for reuse.
    auto reusable = cache.end();
    auto victim = cache.end();
    const bool prune_expired = cache.size() >= kMaximumCachedPaths;
    const auto probe_limit = std::min<std::size_t>(8, cache.size());
    for (std::size_t probes = 0; probes < probe_limit; ++probes) {
      const auto checked = cache.find(recency.back());
      ++metrics.path_cache_reuse_probes;
      if (checked->second.preparing) {
        recency.splice(recency.begin(), recency, checked->second.position);
        continue;
      }
      if (!checked->second.value.owner.expired() &&
          checked->second.last_frame + 1 >= path_cache_frame()) {
        if (victim == cache.end()) victim = checked;
        recency.splice(recency.begin(), recency, checked->second.position);
        continue;
      }
      if (reusable == cache.end()) {
        reusable = checked;
        if (!prune_expired) break;
        recency.splice(recency.begin(), recency, checked->second.position);
      } else if (prune_expired) {
        recency.erase(checked->second.position);
        cache.erase(checked);
        ++metrics.path_cache_pruned;
      }
    }
    if (reusable == cache.end() && cache.size() >= kMaximumCachedPaths) {
      reusable = victim;
      if (reusable == cache.end())
        reusable = std::find_if(cache.begin(), cache.end(),
            [](const auto& value) { return !value.second.preparing; });
    }
    if (reusable != cache.end()) {
      auto node = cache.extract(reusable);
      node.key() = source.get();
      *node.mapped().position = source.get();
      entry = cache.insert(std::move(node)).position;
      ++metrics.path_cache_pruned;
    } else {
      recency.push_front(source.get());
      try {
        const auto [created, was_inserted] = cache.try_emplace(
            source.get(), CachedPath{{}, recency.begin()});
        entry = created;
        inserted = was_inserted;
      } catch (...) {
        recency.pop_front();
        throw;
      }
    }
  }
  recency.splice(recency.begin(), recency, entry->second.position);
  entry->second.last_frame = path_cache_frame();
  entry->second.value.owner = source;
  entry->second.preparing = rebuild = true;
  if (inserted) ++metrics.path_resources_created;
  else ++metrics.path_resources_updated;
  metrics.path_cache_entries = cache.size();
  return entry->second;
}
const SkPath& cached_sk_path(
    const std::shared_ptr<const core::CanonicalPath>& source,
    SceneDrawMetrics& metrics) {
  bool rebuild{}, inserted{};
  auto& entry = acquire_cached_path(source, metrics, rebuild, inserted);
  if (rebuild) {
    rebuild_path(entry.value, source, inserted);
    entry.preparing = false;
  }
  return entry.value.path;
}
void visit_cached_sk_paths(std::span<const core::DrawItem> items,
    SceneDrawMetrics& metrics, const std::function<void(const SkPath&)>& visit) {
  struct Pending final {
    CachedPath* entry;
    std::shared_ptr<const core::CanonicalPath> source;
    bool inserted;
  };
  // Bound pinned entries below the cache limit, even for very large populations.
  constexpr std::size_t kBatchSize = 4096;
  std::vector<Pending> pending;
  pending.reserve(std::min(items.size(), kBatchSize));
  std::vector<CachedPath*> ready;
  ready.reserve(std::min(items.size(), kBatchSize));
  for (std::size_t first = 0; first < items.size(); first += kBatchSize) {
    pending.clear();
    ready.clear();
    std::size_t work{};
    for (const auto& item : items.subspan(first, std::min(kBatchSize, items.size() - first))) {
      bool rebuild{}, inserted{};
      auto& entry = acquire_cached_path(item.path, metrics, rebuild, inserted);
      entry.preparing = true;
      ready.push_back(&entry);
      if (rebuild) {
        pending.push_back({&entry, item.path, inserted});
        work += item.path->elements.size();
      }
    }
    try {
      // LRU reuse can assign a builder to a different member every frame. Keep
      // its backing allocations on a stable worker instead of following members.
      // Round-robin entry lanes avoid depending on allocator address alignment.
      const auto lane = [](const Pending& value) {
        return value.entry->lane;
      };
      std::sort(pending.begin(), pending.end(), [&](const auto& a, const auto& b) {
        return lane(a) < lane(b);
      });
      std::array<std::size_t, kPathWorkLanes + 1> offsets{};
      for (const auto& value : pending) ++offsets[lane(value) + 1];
      for (std::size_t i = 1; i <= kPathWorkLanes; ++i) offsets[i] += offsets[i - 1];
      core::parallel_work(kPathWorkLanes, work,
          [&](std::size_t lane_index) {
            for (auto i = offsets[lane_index]; i < offsets[lane_index + 1]; ++i) {
              const auto& value = pending[i];
              rebuild_path(value.entry->value, value.source, value.inserted);
            }
          }, core::WorkOrder::stable);
      // Consume joined paths in painter order without a second cache lookup.
      // Hits stay pinned too, so no batch entry can be recycled before its draw.
      for (const auto* entry : ready) visit(entry->value.path);
    } catch (...) {
      for (auto* entry : ready) entry->preparing = false;
      for (const auto& value : pending) {
        value.entry->value.owner.reset();
      }
      throw;
    }
    for (auto* entry : ready) entry->preparing = false;
  }
}
