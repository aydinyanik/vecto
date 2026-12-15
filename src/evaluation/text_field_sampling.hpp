#pragma once
// A Text object's Fields list (docs/features/data-sources.md 9.5, 9.6). Values are written to
// a disposable evaluation copy only; the authored Text is never changed. Inside a Cloner a
// Clone-space layer reads each copy's ordinal from the walk's chain (route B), so each card
// shows its own row.
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"

#include <memory>
#include <optional>

namespace vecto::core {

class Document;
struct FieldStackSampler;

// The copy's row ordinal for a layer of an object re-evaluated per copy (9.2); 0 outside a Cloner.
[[nodiscard]] std::uint32_t field_layer_ordinal(const EvalContext& eval, const FieldAssignment& layer) noexcept;

struct TextFieldSampling final {
  // Color targets, applied to the evaluated item's first fill and stroke (null: undriven).
  std::shared_ptr<const FieldStackSampler> fill;
  std::shared_ptr<const FieldStackSampler> stroke;
  // A Field stack could not be prepared: the Text is left authored.
  std::optional<EvaluationWarning> warning;
};

// Applies Text Content, size and tracking to `sampled` (the animation-sampled Text). Text
// Content starts from the authored text (a number when it parses as one). A numeric value
// combines through the layer's blend mode, Strength and Mask; a text value replaces it, the
// topmost layer last. A numeric result prints with the list's Decimals and Decimal sign.
// `world` maps the Text to the artboard, where Fields are placed.
[[nodiscard]] TextFieldSampling sample_text_fields(const EvalContext& eval, const Document& document,
                                                   TextIntent& sampled, AffineTransform world);
// The color targets on the evaluated Text item.
void apply_text_field_colors(const TextFieldSampling&, DrawItem& item);

}  // namespace vecto::core
