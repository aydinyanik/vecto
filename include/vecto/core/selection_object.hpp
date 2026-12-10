#pragma once
#include "vecto/core/document_primitives.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct GroupIntent;
// Structural reference expressions, not sampled scalar animation channels.
struct SelectionObjectIntent final {
  std::string include, exclude;
  friend bool operator==(const SelectionObjectIntent&, const SelectionObjectIntent&) = default;
};
struct SelectionObjectResult final {
  std::vector<Uuid> members;
  std::vector<Uuid> roots;
};
[[nodiscard]] const SelectionObjectIntent* selection_object(const Document&, const Uuid&);
[[nodiscard]] bool valid_selection_rules(std::string_view, std::string* error = nullptr);
[[nodiscard]] bool valid_selection_group(const GroupIntent&);
[[nodiscard]] std::string selection_object_path(const Document&, const Uuid&);
[[nodiscard]] SelectionObjectResult resolve_selection_object(const Document&, const Uuid&);
// Whether any enabled Selection Object has `node` among its members, matching its path alone.
[[nodiscard]] bool selection_object_member(const Document&, const Uuid& node);
[[nodiscard]] AffineTransform selection_source_parent(const Document&, const Uuid& owner, const Uuid& source, AffineTransform parent);
// Fields and Effectors parented under a modifier configure it rather than feed it (the hierarchy
// evaluator's input rule); every other child is a source.
[[nodiscard]] bool configures_modifier(const Document&, const Uuid&);
// Expand explicit Selection Object children; retain ordinary child sources. Ancestors win.
[[nodiscard]] std::vector<Uuid> selection_generator_sources(const Document&, const Uuid&);
// An explicit reference list with every Selection Object replaced by its member roots, in
// place and without duplicates; other references stay as they are.
[[nodiscard]] std::vector<Uuid> expand_selection_references(const Document&, const std::vector<Uuid>& references);
}
