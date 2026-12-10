#pragma once

#include "effector_field_evaluator.hpp"
#include "modifier_input_evaluation.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/text_effector.hpp"

namespace vecto::core {

// Whether a sample site holds `ref`. Membership is supplied by the consumer. No
// projection, nearest-point lookup, or evaluation of a referenced output is allowed here.
inline bool selection_sample_holds(const SelectionSample& sample, const SelectionSetRef& ref, const Document* document) {
  if (ref.key.starts_with("characters/")) {
    if (!sample.text_range || !sample.owner || !document || ref.owner != *sample.owner) return false;
    const auto* text = document->find_text(*sample.owner);
    return text && text->enabled &&
        text_selection_contains(*text, std::span{&ref, 1}, sample.text_range->start, sample.text_range->end);
  }
  if (ref.key.starts_with("generated/")) {
    const auto* owner = document ? document->object_of(ref.owner) : nullptr;
    if (!owner || !owner->enabled || !object_selection_enabled(*document, ref.owner, ref.key)) return false;
  }
  if (std::ranges::find(sample.instance_selections, ref) != sample.instance_selections.end()) return true;
  if (sample.path && selection_contains(*sample.path, ref, sample.element)) return true;
  if (!sample.owner || ref.owner != *sample.owner) return false;
  if (ref.key == "generated/result") return true;
  if (!ref.key.starts_with("members/")) return false;
  const auto found = std::ranges::find_if(sample.components, [&](const auto& resource) {
    return resource.kind == ComponentResourceKind::selection_set &&
           resource.domain != ComponentDomain::curve_segment &&
           ref.key == "members/" + resource.id.text();
  });
  return found != sample.components.end() &&
      std::ranges::find(found->member_ids, "occurrence:" + std::to_string(sample.occurrence)) != found->member_ids.end();
}

// 1 where the Field's rows (compiled against the document's sets when prepared) select the site.
inline double sample_selection_field(const InputRestriction* rows, const SelectionSample& sample, const Document* document) {
  return rows && rows->member([&](const SelectionSetRef& ref) { return selection_sample_holds(sample, ref, document); })
      ? 1.0 : 0.0;
}

}  // namespace vecto::core
