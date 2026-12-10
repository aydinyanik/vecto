#include "vignette_effect_evaluation.hpp"
#include "curve_reference.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
namespace vecto::core {
void bind_vignette_effects(const EvalContext& eval, const Document& document,
    std::vector<EvaluatedStyleProgram>& styles, Rect bounds,
    std::shared_ptr<const CanonicalPath> input, AffineTransform owner_inverse, EvaluationQuality quality) {
  for (auto& style : styles) for (auto& effect : style.effects) {
    if (effect.type != EffectType::vignette) continue;
    effect.vignette_contour.reset();
    if (effect.warning && effect.warning->starts_with("Vignette")) effect.warning.reset();
    if (!effect.enabled) continue;
    if (effect.vignette.source == VignetteSource::external) {
      if (effect.vignette_source)
        effect.vignette_contour = evaluated_curve_reference(eval, document, *effect.vignette_source, owner_inverse, quality);
      if (effect.vignette_contour) {
        bool open = false;
        for (const auto& element : effect.vignette_contour->elements) {
          if (element.verb == PathVerb::move) { if (open) break; open = true; }
          if (element.verb == PathVerb::close) open = false;
        }
        if (open) effect.vignette_contour.reset();
      }
      if (!effect.vignette_contour) effect.warning = "Vignette needs an external closed contour";
    } else if (effect.vignette.source == VignetteSource::input_shape && input) effect.vignette_contour = input;
    else if (!bounds.empty()) {
      auto path = std::make_shared<const CanonicalPath>(make_rounded_rectangle_path(bounds.width, bounds.height, 0));
      effect.vignette_contour = transform_canonical_path(path, AffineTransform{1, 0, 0, 1, bounds.x + bounds.width * .5, bounds.y + bounds.height * .5});
    }
  }
}
}
