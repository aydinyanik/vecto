#pragma once
// Parallel evaluation of independent subtrees (architecture plan step 31). Before the serial walk
// of an artboard, `parallel_units` picks subtrees of uncached work whose every node evaluates
// through state a task owns, splitting large plain groups into their children so the units are
// small; tasks evaluate contiguous runs of units. While they run, the evaluator's caches are only
// read: each task records its cache writes in walk order, replayed in task order after the join,
// so the caches end as the serial walk leaves them (up to least-recently-used order). The serial
// walk then takes a unit's result where it reaches that node with the same parent transform, and
// joins its warnings and metrics there, in scene order.
#include "vecto/core/evaluator.hpp"
#include "draw_item_runs.hpp"

#include <cstddef>
#include <deque>
#include <functional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace vecto::core {

struct ParallelWalkWrites final {
  using Evaluator = RectangleEvaluator;
  struct Subtree { Uuid node; std::optional<Evaluator::SubtreeCacheEntry> entry; };  // no entry: drop it
  struct PathHit { ContentFingerprint key; };
  struct PathInsert {
    ContentFingerprint key;
    std::string owner;
    ContentFingerprint group;
    std::size_t bytes{};
    Evaluator::CacheEntry entry;
    std::size_t group_limit{};
  };
  // A cached path rebound to new point selections; applied while the entry still holds `from`.
  struct PathRebind { ContentFingerprint key; std::shared_ptr<const CanonicalPath> from, to; };
  // A deque: references to recorded entries stay valid while later writes are recorded.
  std::deque<std::variant<Subtree, PathHit, PathInsert, PathRebind>> log;
};

// Only warnings produced by this branch make its snapshot ineligible. Preserve
// the first warning in scene order while children report into their parent.
// A deterministic warning (not a fallback, missing resource or failure) is cached
// with the branch and repeated on each hit. The slot keeps one warning, so a branch
// also remembers whether any descendant ended with a warning that is not
// deterministic, even when an earlier one won.
struct BranchWarningScope final {
  std::optional<EvaluationWarning>& warning;
  std::optional<EvaluationWarning> previous;
  BranchWarningScope*& current;
  BranchWarningScope* parent;
  bool uncacheable_descendant{};
  BranchWarningScope(std::optional<EvaluationWarning>& target, BranchWarningScope*& innermost)
      : warning(target), previous(std::exchange(target, std::nullopt)), current(innermost),
        parent(std::exchange(innermost, this)) {}
  BranchWarningScope(const BranchWarningScope&) = delete;
  BranchWarningScope& operator=(const BranchWarningScope&) = delete;
  // The branch's result may be cached, with its warning if it has one.
  [[nodiscard]] bool cacheable() const noexcept {
    return !uncacheable_descendant && (!warning || warning->deterministic);
  }
  ~BranchWarningScope() {
    current = parent;
    if (parent && !cacheable()) parent->uncacheable_descendant = true;
    if (previous) warning = std::move(previous);
  }
};

inline constexpr std::uint64_t kEmptyBranch = ~std::uint64_t{};
struct EvaluatedBranch final {
  DrawItemRuns items;
  std::vector<ManipulationProxy> manipulation_proxies;
  // The branch evaluates the same under a translated parent (see SubtreeCacheEntry).
  bool translatable{};
  // The stored result delivered unmoved, kEmptyBranch for a hidden or disabled branch, else 0.
  std::uint64_t cache_generation{};
  EvaluatedOccurrences occurrences{};
};

// What one strand of the walk updates: the serial walk's, or a parallel task's own.
struct WalkState final {
  EvaluationMetrics& update;
  std::optional<EvaluationWarning>& warning;
  std::optional<EvaluationWarning>& nonfatal_warning;
  std::unordered_set<Uuid>& resolving_points;
  std::unordered_set<Uuid>& resolving_geometry;
  bool& reference_deformers;
  BranchWarningScope*& branch_warning_scope;
  ParallelWalkWrites* writes{};
  // An Instance's source walk reads its override overlay (INSTANCE-002); null: the walk's document.
  const Document* document{};
};

// A subtree a parallel task evaluates ahead of the walk, as the walk would: under a parent of plain
// groups, with that parent's transform and paint visibility, cached and without hidden members.
struct ParallelUnit final {
  Uuid node;
  AffineTransform parent_matrix;
  bool paint_visible{};
  std::size_t work{};  // uncached nodes
};

// A unit's result, joined into the strand that reaches its node.
struct ParallelChild final {
  AffineTransform parent_matrix;
  EvaluatedBranch branch;
  EvaluationMetrics update;
  std::optional<EvaluationWarning> warning, nonfatal_warning;
  bool uncacheable_descendant{};
};
using ParallelResults = std::unordered_map<Uuid, ParallelChild>;

// into += from, member by member (every metric the walk counts is a sum).
void accumulate_metrics(EvaluationMetrics& into, const EvaluationMetrics& from) noexcept;

// Whether `id` evaluates only through per-task state and replayed cache writes: plain and layout
// groups (without Layout Fields), paths, rectangles, primitives, still images and paint layers,
// none of them graph-driven, a point source, a physics fluid or force.
[[nodiscard]] bool parallel_walk_node(const Document& document, const Uuid& id, const GraphEvaluation& graphs);

// The units for `lanes` threads under the artboard's roots, in walk order; none when the uncached
// work (nodes for which `uncached` holds, below no cached node) is too small to share.
[[nodiscard]] std::vector<ParallelUnit> parallel_units(const Document& document, const ArtboardIntent& artboard,
    AffineTransform board, const std::function<bool(const Uuid&)>& uncached, const GraphEvaluation& graphs,
    std::size_t lanes);

// Groups consecutive units into at most `lanes` index ranges [first, last) of similar work, each
// worth at least `task_nodes`. Fewer than two ranges means: evaluate serially.
[[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> parallel_unit_ranges(
    std::span<const ParallelUnit> units, std::size_t lanes, std::size_t task_nodes);

// Evaluates the units as tasks on the shared pool, `evaluate(strand, unit)` each, then hands each
// task's writes to `replay` in task order. Adds the task count to `tasks`.
[[nodiscard]] ParallelResults run_parallel_units(std::span<const ParallelUnit> units,
    const std::function<EvaluatedBranch(WalkState&, const ParallelUnit&)>& evaluate,
    const std::function<void(ParallelWalkWrites&)>& replay, std::uint64_t& tasks);

// The serial walk's use of a unit: the result for `node` under `parent_matrix`, joined into the
// strand (metrics, the first warning in scene order, an uncacheable descendant), or nothing.
[[nodiscard]] std::optional<EvaluatedBranch> take_parallel(WalkState& state, ParallelResults& results,
    const Uuid& node, AffineTransform parent_matrix);

}  // namespace vecto::core
