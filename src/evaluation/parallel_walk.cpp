#include "parallel_walk.hpp"

#include "vecto/core/attachment.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <atomic>
#include <unordered_set>

#include "cache_budgets.hpp"

namespace vecto::core {

void accumulate_metrics(EvaluationMetrics& into, const EvaluationMetrics& from) noexcept {
  // Every member is listed: a new metric must be added here.
  static_assert(sizeof(EvaluationMetrics) == 72 * 8);
  into.updates += from.updates; into.source_path_evaluations += from.source_path_evaluations;
  into.path_hits += from.path_hits; into.path_misses += from.path_misses;
  into.draw_updates += from.draw_updates; into.dirty_region_candidates += from.dirty_region_candidates;
  into.dirty_candidate_union_area += from.dirty_candidate_union_area;
  into.scene_generation += from.scene_generation; into.geometry_version += from.geometry_version;
  into.paint_version += from.paint_version; into.renderer_submissions += from.renderer_submissions;
  into.surface_allocations += from.surface_allocations;
  into.intent_items_examined += from.intent_items_examined;
  into.scene_items_rebuilt += from.scene_items_rebuilt;
  into.document_traversals += from.document_traversals;
  into.scene_publications += from.scene_publications;
  into.active_marker_updates += from.active_marker_updates;
  into.group_evaluations += from.group_evaluations;
  into.parallel_tasks += from.parallel_tasks; into.flattened_rows += from.flattened_rows;
  into.text_reshapes += from.text_reshapes; into.text_outline_builds += from.text_outline_builds;
  into.text_paint_updates += from.text_paint_updates;
  into.text_transform_reuses += from.text_transform_reuses;
  into.text_cache_hits += from.text_cache_hits; into.text_cache_misses += from.text_cache_misses;
  into.text_cache_evictions += from.text_cache_evictions;
  into.stale_text_publications_rejected += from.stale_text_publications_rejected;
  into.bend_evaluations += from.bend_evaluations; into.bend_cache_hits += from.bend_cache_hits;
  into.bend_cache_misses += from.bend_cache_misses;
  into.bend_subdivided_segments += from.bend_subdivided_segments;
  into.stale_bend_publications_rejected += from.stale_bend_publications_rejected;
  into.boolean_evaluations += from.boolean_evaluations;
  into.boolean_cache_hits += from.boolean_cache_hits;
  into.boolean_cache_misses += from.boolean_cache_misses;
  into.boolean_operation_failures += from.boolean_operation_failures;
  into.stale_boolean_publications_rejected += from.stale_boolean_publications_rejected;
  into.appearance_resolutions += from.appearance_resolutions;
  into.appearance_owner_invalidations += from.appearance_owner_invalidations;
  into.appearance_visual_bounds_invalidations += from.appearance_visual_bounds_invalidations;
  into.effect_resolutions += from.effect_resolutions;
  into.effect_bounds_evaluations += from.effect_bounds_evaluations;
  into.shadow_blur_reuses += from.shadow_blur_reuses;
  into.stale_effect_publications_rejected += from.stale_effect_publications_rejected;
  into.material_resolutions += from.material_resolutions;
  into.material_cache_hits += from.material_cache_hits;
  into.material_cache_misses += from.material_cache_misses;
  into.material_samples += from.material_samples;
  into.stale_material_publications_rejected += from.stale_material_publications_rejected;
  into.boolean_input_contours += from.boolean_input_contours;
  into.boolean_input_segments += from.boolean_input_segments;
  into.boolean_result_contours += from.boolean_result_contours;
  into.boolean_result_segments += from.boolean_result_segments;
  into.generate_evaluations += from.generate_evaluations;
  into.generate_cache_hits += from.generate_cache_hits;
  into.generate_cache_misses += from.generate_cache_misses;
  into.generate_input_segments += from.generate_input_segments;
  into.generate_output_segments += from.generate_output_segments;
  into.generate_overflows += from.generate_overflows; into.cloner_instances += from.cloner_instances;
  into.cloner_source_items += from.cloner_source_items;
  into.instance_replay_hits += from.instance_replay_hits; into.instance_replay_misses += from.instance_replay_misses;
  into.cloner_transform_updates += from.cloner_transform_updates;
  into.arc_length_table_builds += from.arc_length_table_builds;
  into.arc_length_cache_hits += from.arc_length_cache_hits;
  into.arc_length_cache_misses += from.arc_length_cache_misses;
  into.arc_length_evaluated_segments += from.arc_length_evaluated_segments;
  into.text_cache_bytes += from.text_cache_bytes; into.last_duration_ms += from.last_duration_ms;
  into.cumulative_duration_ms += from.cumulative_duration_ms;
}

bool parallel_walk_node(const Document& document, const Uuid& id, const GraphEvaluation& graphs) {
  const auto* object = document.object_of(id);
  if (!object || !object->node_graphs.empty() || graphs.geometry.contains(id.text()) ||
      document.point_source(id) || document.physics.fluid(id) || document.physics.find_physics_force(id))
    return false;
  if (const auto* group = document.find_group(id))
    return !group->dimension && !group->filter_layer && !group->recording && !group->perspective && !group->editorial &&
        !group->composition && !group->camera && !group->alembic && !group->alembic_proxy &&
        !group->drawing_sheet && !group->bone && group->layout_fields.empty();
  if (const auto* image = document.raster.find_image(id)) return !image->video;
  return document.find_path(id) || document.find_primitive(id) ||
      document.raster.find_paint_layer(id);
}

namespace {

// Uncached nodes worth sharing at all, and worth one task. Below them the fork, the scan and the
// replay cost more than they save (a 300-node tree evaluates in about 1 ms).
constexpr std::size_t kParallelNodes = 512;
constexpr std::size_t kTaskNodes = 128;

struct Measure {
  bool eligible{};
  std::size_t work{};
};

}  // namespace

std::vector<ParallelUnit> parallel_units(const Document& document, const ArtboardIntent& artboard,
    AffineTransform board, const std::function<bool(const Uuid&)>& uncached, const GraphEvaluation& graphs,
    std::size_t lanes) {
  std::vector<ParallelUnit> units;
  // Uncached nodes below no cached node: a drag touches a few, so this check stays cheap.
  std::size_t pending{};
  const auto count = [&](auto&& self, const Uuid& id) -> void {
    if (pending >= kParallelNodes || !uncached(id)) return;
    ++pending;
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& root : artboard.children) count(count, root);
  if (pending < kParallelNodes) return units;
  // Per node: whether its whole subtree is eligible, and its uncached nodes below no cached node.
  std::unordered_map<Uuid, Measure> measures;
  const auto measure = [&](auto&& self, const Uuid& id, bool cached) -> Measure {
    Measure result{parallel_walk_node(document, id, graphs), 0};
    cached = cached || !uncached(id);
    result.work = !cached;
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) {
        const auto inner = self(self, child, cached);
        result.eligible = result.eligible && inner.eligible;
        result.work += inner.work;
      }
    measures[id] = result;
    return result;
  };
  std::size_t total{};
  for (const auto& root : artboard.children) total += measure(measure, root, false).work;
  const auto target = std::max(kTaskNodes / 2, total / std::max<std::size_t>(lanes * 3, 1));
  // A unit is an eligible subtree with work; a larger one, or one holding an ineligible node, is
  // split when it is an uncached, visible, enabled plain group (its transform alone places its
  // children), so its children become units and the group itself evaluates in the walk.
  const auto split = [&](auto&& self, const Uuid& id, AffineTransform parent, bool paint_visible) -> void {
    const auto& at = measures.at(id);
    if (!at.work) return;
    const auto* group = document.find_group(id);
    const bool splittable = group && !group->layout && parallel_walk_node(document, id, graphs) && uncached(id) &&
        document.enabled_of(id) != false && document.children_of(id);
    if (at.eligible && (at.work <= target || !splittable)) {
      units.push_back({id, parent, paint_visible, at.work});
      return;
    }
    if (!splittable) return;
    const auto visibility = document.visibility_of(id).value_or(Visibility::off);
    const bool visible = visibility == Visibility::inherit ? paint_visible : visibility == Visibility::on;
    const auto matrix = compose(parent, attachment_local_matrix(document, id));
    for (const auto& child : *document.children_of(id)) self(self, child, matrix, visible);
  };
  for (const auto& root : artboard.children) split(split, root, board, true);
  return units;
}

std::vector<std::pair<std::size_t, std::size_t>> parallel_unit_ranges(
    std::span<const ParallelUnit> units, std::size_t lanes, std::size_t task_nodes) {
  std::size_t total{};
  for (const auto& unit : units) total += unit.work;
  const auto tasks = std::min({lanes, units.size(), total / std::max<std::size_t>(task_nodes, 1)});
  std::vector<std::pair<std::size_t, std::size_t>> ranges;
  if (tasks < 2) return ranges;
  // Close a range once its share of the total is reached.
  std::size_t done{}, first{};
  for (std::size_t index = 0; index < units.size(); ++index) {
    done += units[index].work;
    if (ranges.size() + 1 < tasks && done * tasks >= total * (ranges.size() + 1)) {
      ranges.emplace_back(first, index + 1);
      first = index + 1;
    }
  }
  if (first != units.size()) ranges.emplace_back(first, units.size());
  return ranges;
}

ParallelResults run_parallel_units(std::span<const ParallelUnit> units,
    const std::function<EvaluatedBranch(WalkState&, const ParallelUnit&)>& evaluate,
    const std::function<void(ParallelWalkWrites&)>& replay, std::uint64_t& tasks) {
  const auto ranges = parallel_unit_ranges(units, WorkPool::shared().lanes(), kTaskNodes);
  ParallelResults results;
  if (ranges.empty()) return results;
  std::vector<std::vector<std::pair<Uuid, ParallelChild>>> evaluated(ranges.size());
  std::vector<ParallelWalkWrites> writes(ranges.size());
  WorkGroup group;
  for (std::size_t task = 0; task < ranges.size(); ++task)
    group.run([&, task] {
      BranchWarningScope* scope{};
      std::unordered_set<Uuid> points, geometry;
      bool deformers{};
      auto& out = evaluated[task];
      out.reserve(ranges[task].second - ranges[task].first);
      for (auto index = ranges[task].first; index < ranges[task].second; ++index) {
        const auto& unit = units[index];
        auto& child = out.emplace_back(unit.node, ParallelChild{unit.parent_matrix, {}, {}, {}, {}, {}}).second;
        WalkState strand{child.update, child.warning, child.nonfatal_warning, points, geometry, deformers,
                         scope, &writes[task]};
        // Stands in for the parent's scope, which only learns whether a descendant was uncacheable.
        BranchWarningScope parent(child.nonfatal_warning, scope);
        child.branch = evaluate(strand, unit);
        child.uncacheable_descendant = parent.uncacheable_descendant;
        if (child.warning) break;  // the walk stops at this unit
      }
    });
  group.wait();
  for (auto& task : writes) replay(task);
  for (auto& task : evaluated)
    for (auto& [node, child] : task) results.emplace(node, std::move(child));
  tasks += ranges.size();
  return results;
}

std::optional<EvaluatedBranch> take_parallel(WalkState& state, ParallelResults& results,
    const Uuid& node, AffineTransform parent_matrix) {
  if (state.writes || results.empty()) return std::nullopt;
  const auto found = results.find(node);
  if (found == results.end() || !(found->second.parent_matrix == parent_matrix)) return std::nullopt;
  auto& child = found->second;
  accumulate_metrics(state.update, child.update);
  // The first warning in scene order wins, as the parent's warning scope keeps it.
  if (child.nonfatal_warning && !state.nonfatal_warning) state.nonfatal_warning = std::move(child.nonfatal_warning);
  if (child.warning) state.warning = std::move(child.warning);
  if (child.uncacheable_descendant && state.branch_warning_scope)
    state.branch_warning_scope->uncacheable_descendant = true;
  auto branch = std::move(child.branch);
  results.erase(found);
  return branch;
}

RectangleEvaluator::SubtreeCacheEntry& RectangleEvaluator::subtree_entry(const Uuid& node, ParallelWalkWrites* writes) {
  if (!writes) return subtree_cache_[node];
  auto& write = std::get<ParallelWalkWrites::Subtree>(writes->log.emplace_back(ParallelWalkWrites::Subtree{node, {}}));
  return write.entry.emplace();
}

void RectangleEvaluator::drop_subtree_entry(const Uuid& node, ParallelWalkWrites* writes) {
  if (writes) writes->log.emplace_back(ParallelWalkWrites::Subtree{node, std::nullopt});
  else subtree_cache_.erase(node);
}

std::uint64_t RectangleEvaluator::next_subtree_generation() noexcept {
  // Parallel roots draw generations concurrently; only their uniqueness matters.
  return std::atomic_ref(subtree_generation_).fetch_add(1, std::memory_order_relaxed) + 1;
}

const RectangleEvaluator::CacheEntry* RectangleEvaluator::find_path_entry(
    const ContentFingerprint& key, ParallelWalkWrites* writes) {
  if (!writes) return paths_.find(key);
  const auto* found = paths_.peek(key);
  if (found) writes->log.emplace_back(ParallelWalkWrites::PathHit{key});
  return found;
}

const RectangleEvaluator::CacheEntry& RectangleEvaluator::store_path_entry(const ContentFingerprint& key,
    std::string owner, ContentFingerprint group, std::size_t bytes, CacheEntry entry, std::size_t group_limit,
    ParallelWalkWrites* writes) {
  if (!writes)
    return paths_.insert_bounded(key, std::move(owner), group, bytes, std::move(entry), group_limit,
                                 kPathCacheEntries, kPathCacheBytes);
  auto& write = writes->log.emplace_back(
      ParallelWalkWrites::PathInsert{key, std::move(owner), group, bytes, std::move(entry), group_limit});
  return std::get<ParallelWalkWrites::PathInsert>(write).entry;
}

void RectangleEvaluator::replay_parallel_writes(ParallelWalkWrites& writes) {
  for (auto& write : writes.log) {
    if (auto* subtree = std::get_if<ParallelWalkWrites::Subtree>(&write)) {
      if (subtree->entry) subtree_cache_[subtree->node] = std::move(*subtree->entry);
      else subtree_cache_.erase(subtree->node);
    } else if (const auto* hit = std::get_if<ParallelWalkWrites::PathHit>(&write)) {
      paths_.touch(hit->key);
    } else if (auto* insert = std::get_if<ParallelWalkWrites::PathInsert>(&write)) {
      (void)paths_.insert_bounded(insert->key, std::move(insert->owner), insert->group, insert->bytes,
          std::move(insert->entry), insert->group_limit, kPathCacheEntries, kPathCacheBytes);
    } else if (const auto* rebind = std::get_if<ParallelWalkWrites::PathRebind>(&write)) {
      if (auto* cached = paths_.find(rebind->key); cached && cached->path == rebind->from) cached->path = rebind->to;
    }
  }
  writes.log.clear();
}

}  // namespace vecto::core
