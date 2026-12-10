#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/modifier_input_intent.hpp"
#include "vecto/core/selection_set.hpp"

#include <span>
#include <string>
#include <vector>

namespace vecto::core {

// The Input rows of a modifier, or of a Selection Set Field (which uses only its rows).
template <class D> [[nodiscard]] match_const_t<D, ModifierInput>* modifier_input_in(D& doc, const Uuid& owner) noexcept(std::is_const_v<D>) {
  if (auto* bend = find_in<BendIntent>(doc, owner)) return &bend->input;
  if (auto* generate = find_in<GenerateModifierIntent>(doc, owner); generate && generate_reads_input(generate->kind))
    return &generate->input;
  if (auto* field = find_in<FieldIntent>(doc, owner); field && field->kind == FieldKind::selection_set)
    return &field->input;
  return nullptr;
}
// Whether the owner is a modifier, whose Input also has Unselected and Contour Match.
[[nodiscard]] inline bool modifier_input_restricts(const Document& doc, const Uuid& owner) noexcept {
  return modifier_input_in(doc, owner) && !doc.find_field(owner);
}
[[nodiscard]] inline const ModifierInput* modifier_input(const Document& doc, const Uuid& owner) noexcept {
  return modifier_input_in(doc, owner);
}
[[nodiscard]] inline ModifierInput* mutable_modifier_input(Document& doc, const Uuid& owner) {
  return modifier_input_in(doc, owner);
}
[[nodiscard]] inline bool modifier_input_per_contour(const Document& doc, const Uuid& owner) noexcept {
  const auto* generate = doc.find_generate_modifier(owner);
  return generate && generate_input_per_contour(generate->kind);
}

template <class D> [[nodiscard]] match_const_t<D, InputRow>* input_row_in(D& doc, const Uuid& owner, const Uuid& row) noexcept(std::is_const_v<D>) {
  auto* input = modifier_input_in(doc, owner);
  if (!input) return nullptr;
  for (auto& value : input->rows)
    if (value.id == row) return &value;
  return nullptr;
}

// Keyable addresses of one row.
[[nodiscard]] std::vector<std::string> input_row_properties(const InputRow& row);

// The user-facing name of a set: a point tag's or character set's name, a generated
// output's English name or a member set's name. Empty when the set no longer exists.
[[nodiscard]] std::string selection_set_display_name(const Document& document, const SelectionSetRef& ref);

// Sets an owner publishes (point tags, enabled outputs, character and member sets).
[[nodiscard]] std::vector<SelectionSetRef> object_selection_sets(const Document& document, const Uuid& owner);

// Every node under the artboards, depth first in paint order.
[[nodiscard]] std::vector<Uuid> document_nodes(const Document& document);
// Every set the document publishes (point tags, enabled outputs, character and member sets).
[[nodiscard]] std::vector<SelectionSetRef> document_selection_sets(const Document& document);
// The sets an Input's enabled rows name, among `sets`.
[[nodiscard]] std::vector<SelectionSetRef> input_matched_sets(const Document& document, const ModifierInput& input,
                                                             std::span<const SelectionSetRef> sets);
// Owner and set names a node publishes; renaming changes what name rows match.
[[nodiscard]] std::size_t selection_name_signature(const Document& document, const Uuid& node);

// Distinct set names reaching a modifier's input, case-insensitively, with the
// names of the owners publishing each (one per owner); in input order. With
// `unpublished`, outputs not switched on are listed too, in `unpublished`.
struct InputSetName final {
  std::string name;
  std::vector<std::string> owners;
  std::vector<SelectionSetRef> unpublished;
  bool published{};  // at least one owner publishes it
};
// Whether a row's patterns match a set in `catalog`.
[[nodiscard]] bool input_row_matches(const InputRow& row, const std::vector<InputSetName>& catalog);
[[nodiscard]] std::vector<InputSetName> input_set_catalog(const Document& document, const Uuid& modifier,
                                                           bool unpublished = false);
// Switches on the outputs a modifier's new or renamed rows name exactly (no
// wildcards) that reach its input but are off. Selection Set Fields, which read the
// whole document, never switch outputs on. False when an output cannot be changed.
[[nodiscard]] bool publish_named_outputs(Document& document, const Uuid& modifier, const ModifierInput* before,
                                         const ModifierInput& after);

}  // namespace vecto::core
