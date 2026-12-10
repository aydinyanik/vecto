#pragma once
// The document an Instance's source walk reads (INSTANCE-002): the evaluated document
// itself while the Instance overrides nothing, else a copy whose overridden source
// nodes read their override values through a node overlay. Overrides never write
// authored or sampled intent.
#include "parallel_walk.hpp"
#include "vecto/core/document.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vecto::core {

struct InstanceOverrideOverlays final {
  // An owned document for the Instance's source walk, or no value without overrides.
  // `rejected` receives overrides the target property now refuses.
  [[nodiscard]] std::optional<Document> walk_document(const Document& document, const InstanceIntent& instance,
                                              std::vector<Uuid>& rejected);

  // The Instance's source output (INSTANCE-002 §6.3). Instances with the same source,
  // override values, visibility and rotation/scale share one evaluation: a translatable
  // replay, free of warnings and 3D layer contexts, is moved to the next Instance's position
  // and owner. Otherwise `evaluate` walks the source.
  [[nodiscard]] EvaluatedBranch source_branch(WalkState& state, const Document& document,
      const InstanceIntent& instance, const std::unordered_set<Uuid>& affected, AffineTransform node_matrix,
      const Uuid& owner, bool include_hidden, bool paint_visible, const std::function<EvaluatedBranch()>& evaluate);
  // Replays follow the subtree cache: cleared with it, and dropped with a source's branch.
  void clear() noexcept { replays_.clear(); }
  void drop_replays(const Uuid& source);

 private:
  // Override values are written here, one target record at a time, then copied out.
  // It is re-copied only when the document's structure changes, so its stores detach
  // once per structure rather than once per Instance and frame.
  Document scratch_;
  std::string scratch_document_;
  std::uint64_t scratch_structure_{};

  struct Replay final {
    Uuid source;
    std::string document;
    std::uint64_t checked_revision{};  // the revision its source subtree was last found unaffected
    AffineTransform parent_matrix;
    Uuid owner;
    std::vector<DrawItemRun> runs;
    std::vector<ManipulationProxy> proxies;
    EvaluatedOccurrences occurrences;  // paint-order markers only
  };
  std::unordered_map<std::string, Replay> replays_;
};

}  // namespace vecto::core
