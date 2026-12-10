#pragma once

#include "vecto/core/evaluator.hpp"

#include <optional>
#include <vector>

namespace vecto::core {

struct MaskObjectIntent;

// Appends one mask binding program per Mask object directly under `owner`, in
// hierarchy order, after the owner's own Styles. Each program carries the Mask's
// (linked) shared settings, its component target, its follow offset and its Mask FX
// (the settings Mask's Style effects, rooted at the binding).
void append_mask_object_programs(const Document& document, const Uuid& owner,
                                 std::vector<EvaluatedStyleProgram>& styles,
                                 std::optional<EvaluationWarning>* warning);
// One Mask's program; a root Mask (no owner) masks everything behind it, and a Mask on an
// FX Layer limits where the layer's FX show.
void append_mask_object_program(const Document& document, const std::optional<Uuid>& owner,
                                const MaskObjectIntent& mask, std::vector<EvaluatedStyleProgram>& styles,
                                std::optional<EvaluationWarning>* warning);

}  // namespace vecto::core
