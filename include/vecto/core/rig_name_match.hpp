#pragma once
// Finding one character's objects on another by name (pose library, rigging Stage 11b; clip
// binding, docs/plans/animation-layers-and-clips.md section 6). A name only suggests a match:
// callers bind what they find explicitly and never look names up again while playing.
#include "vecto/core/document_value_types.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;

struct RigNameMatch final {
  std::optional<Uuid> match;
  // The same-named objects in the scope when no single one wins; empty when none has the name.
  std::vector<Uuid> candidates;
};

// Matches against the objects of `scope` in `target`: the one object with the same name or,
// among several, the only one whose parent has the same name as the source object's parent.
class RigNameMatcher final {
 public:
  RigNameMatcher(const Document& target, const std::vector<Uuid>& scope);
  [[nodiscard]] RigNameMatch match(const Document& source, const Uuid& object) const;
  [[nodiscard]] bool empty() const noexcept { return named_.empty(); }

 private:
  const Document& target_;
  std::unordered_map<std::string, std::vector<Uuid>> named_;
};

}  // namespace vecto::core
