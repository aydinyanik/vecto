#pragma once
// Private to the shared node-graph engine: validation of a pass's graph property writes.
//
// The engine's contract (unchanged): a writer's value is valid when apply_graph_property_sample
// accepts it on one copy of the pass's document that accumulates every write validated before it in
// the pass. Copying the document (and detaching the store of the first written object) dominated a
// pass of transform links, so the copy is deferred: a write through a descriptor whose write cannot
// fail once apply_graph_property_sample's checks pass (graph_write_cannot_fail) is checked read-only
// against the pass's document by those same checks (graph_property_sample_binding) and recorded.
// Those writes change only the written channels (and reset the authored affine); their checks read
// only whether the owner has a transform, is an Alembic proxy or a constraint, which no such write
// changes, so the checks give the answer the accumulated copy would. The first write through any
// other descriptor materializes the copy, replays the recorded writes in order (reproducing the
// accumulated state exactly) and from then on every write is validated on the copy as before.
#include "vecto/core/document.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core::graph_engine {
// True for the descriptors the deferred path may check read-only: the local TRS channels
// (transform.position/rotation/scale/origin), whose write fails only for an owner without a
// transform, which their type check already rejects.
[[nodiscard]] bool graph_write_cannot_fail(const PropertyBinding&) noexcept;

class GraphWriteValidation final {
 public:
  // `document` is the pass's input document; it outlives the validation.
  explicit GraphWriteValidation(const Document& document) noexcept : document_(document) {}
  // apply_graph_property_sample on the accumulated document. `property` must outlive the pass and
  // `named` must be bind_authored_property(property).
  [[nodiscard]] bool apply(const Uuid& owner, std::string_view property, const AnimationValue& value,
                           const PropertyBinding& named);
  // True once a write needed the materialized copy (diagnostics and tests).
  [[nodiscard]] bool materialized() const noexcept { return copy_.has_value(); }

 private:
  struct Accepted final {
    Uuid owner;
    std::string_view property;
    AnimationValue value;
  };
  const Document& document_;
  std::optional<Document> copy_;
  std::vector<Accepted> accepted_;
};
}  // namespace vecto::core::graph_engine
