#pragma once
// Clone space (fields-effectors.md, Assignment behavior): a Field layer whose consumer sits inside
// a Cloner can sample its Field where each copy is placed instead of where the source is authored.
// The Cloner re-evaluates only the sources holding such layers, once per member; the rest of the
// branch keeps one shared result.
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"

#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::core {

// Copies one Cloner evaluation re-evaluates individually; further copies share the
// Document-space sources, with a warning.
inline constexpr std::size_t kMaxCloneSpaceMembers = 4096;

// The walk's re-evaluation of one Cloner's sources for a member of source `index` placed by
// `link`. Nullopt: that source holds no Clone-space layer, so the member shares the current sources.
struct CloneMemberSources final {
  Uuid cloner;
  std::function<std::optional<std::vector<DrawItem>>(const CloneSpaceChain& link, std::uint32_t index)> evaluate;
  // Per source index: the source child when it holds a Clone-space layer (else empty). Such a
  // source has copies even when its shared pass draws nothing; they keep its pivot slot.
  std::vector<Uuid> roots;
};

// Binds a copy of the slot's context for one scope, with another Clone-space chain and the
// member sources of the Cloner being generated.
class CloneSpaceScope final {
 public:
  CloneSpaceScope(const EvalContext*& slot, const CloneSpaceChain* chain, const CloneMemberSources* sources);

 private:
  EvalContext context_;
  EvalContextBinding binding_;
};

// One Cloner visit of the walk whose children hold Clone-space layers reaching it. The shared
// pass evaluates under an identity link, so the Cloner is the innermost link for its sources.
struct CloneSourcePlan final {
  struct Source final {
    Uuid id;
    AffineTransform parent;
    bool reaches{};
    // Its Clone-space layers all read Data Source rows: copies differ by ordinal only.
    bool rows_only{};
  };
  CloneSpaceChain shared_link;
  std::vector<std::pair<Uuid, bool>> child_reaches;
  std::vector<Uuid> rows_only_children;
  bool leaf_reaches{};          // one of the Cloner's leaf modifiers holds such a layer
  std::vector<Source> sources;  // per source index, in walk order
  bool include_hidden{};
  std::vector<DrawItem> shared;  // the shared pass's sources before the leaf modifiers

  using Walk = std::function<std::vector<DrawItem>(const Uuid& child, AffineTransform parent)>;
  using Leaf = std::function<std::vector<DrawItem>(std::vector<DrawItem>)>;
  void add_source(const Uuid& child, AffineTransform parent, bool hidden);
  [[nodiscard]] std::vector<Uuid> roots() const;
  [[nodiscard]] bool rows_only(std::uint32_t index) const noexcept {
    return index < sources.size() && sources[index].rows_only;
  }
  // A member's sources, evaluated under the member's link bound by the caller: its source
  // re-walked uncached when it reaches the Cloner, then the leaf modifiers (if any) over every
  // source, as the shared pass does.
  [[nodiscard]] std::optional<std::vector<DrawItem>> member(std::uint32_t index, const Walk& walk, const Leaf& leaf) const;
};
// The plan for `cloner` under the walk's chain `outer`, or nullopt when nothing reaches it.
[[nodiscard]] std::optional<CloneSourcePlan> clone_source_plan(const Document& document, const Uuid& cloner,
                                                               const CloneSpaceChain* outer);

// Owners whose Field layers can sample a Clone space: hierarchy consumers the walk evaluates with
// its context (Generate modifiers other than Cloners and Particle Systems, deformers, rectangles,
// primitives and Text).
[[nodiscard]] bool clone_space_owner(const Document& document, const Uuid& owner);
// The Cloner nearest above `node`, if any.
[[nodiscard]] std::optional<Uuid> nearest_cloner(const Document& document, const Uuid& node);
// Whether the subtree at `root` holds an enabled Clone-space layer that differs between members
// of `cloner`: Final Clone anywhere, Nearest Clone when `cloner` is the owner's nearest Cloner.
// A nested Cloner whose Effectors read Final Clone Data Source rows also differs.
[[nodiscard]] bool clone_space_reaches(const Document& document, const Uuid& cloner, const Uuid& root);
// The world mapping a Clone-space layer applies to its consumer before sampling: the innermost
// member for Nearest Clone, every enclosing member for Final Clone.
[[nodiscard]] AffineTransform clone_space_to_source(const CloneSpaceChain& chain, FieldCloneSpace space) noexcept;

}  // namespace vecto::core
