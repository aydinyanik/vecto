#include "halftone_effect_evaluation.hpp"
#include "curve_reference.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/geometry/halftone_glyphs.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
bool has_field_layers(const Document& document, const EvaluatedStyleProgram& style, const EvaluatedEffect& effect) {
  const auto* entries = document.effects.effect_entries(style.definition, effect.effect);
  return entries && std::ranges::any_of(*entries, [&](const auto& entry) {
    return entry.id == effect.effect && !entry.fields.empty();
  });
}
} // namespace

void bind_halftone_effects(const EvalContext& eval, const Document& document, std::vector<EvaluatedStyleProgram>& styles,
                           double fps, EvaluationQuality quality) {
  for (auto& style : styles)
    for (auto& effect : style.effects) {
      if (effect.type != EffectType::halftone) continue;
      effect.halftone_glyphs = {};
      effect.halftone_seconds = 0;
      if (effect.warning && effect.warning->starts_with("Halftone")) effect.warning.reset();
      if (!effect.enabled || !halftone_fx_uses_glyphs(effect.halftone)) continue;
      const auto& settings = effect.halftone;
      std::vector<geometry::HalftoneGlyph> glyphs;
      if (settings.shape == HalftoneShape::characters) {
        auto shaped = geometry::halftone_character_glyphs(settings.characters, settings.font_family, settings.font_style);
        glyphs = std::move(shaped.glyphs);
        if (!shaped.warning.empty()) effect.warning = std::move(shaped.warning);
      } else {
        // A Selection Object in the list stands for its member objects.
        for (const auto& id : expand_selection_references(document, effect.halftone_shapes)) {
          if (glyphs.size() >= kHalftoneMaxGlyphs) break;
          if (const auto path = evaluated_curve_reference(eval, document, id, {}, quality)) {
            auto glyph = geometry::normalized_halftone_shape(*path);
            if (glyph.path) glyphs.push_back(std::move(glyph));
          }
        }
        if (glyphs.empty()) {
          effect.warning = "Halftone Shape Set needs vector shapes";
          continue;
        }
      }
      if (glyphs.empty()) continue;
      effect.halftone_glyphs.set = std::make_shared<const geometry::HalftoneGlyphSet>(
          geometry::make_halftone_glyph_set(std::move(glyphs), settings.order));
      if (fps > 0 && halftone_fx_time_driven(settings, has_field_layers(document, style, effect)))
        effect.halftone_seconds = eval.frame_of(document) / fps;
    }
}
} // namespace vecto::core
