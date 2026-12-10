#include "vecto/core/evaluator.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/fx_graph.hpp"
#include "mask_object_evaluation.hpp"
#include "graph_field_layers.hpp"
#include "graph_image_program.hpp"
#include "curve_reference.hpp"
#include "vecto/core/lens_distortion_mapping.hpp"
#include "vecto/core/swirl_bounds.hpp"
#include "vecto/core/projected_shadow.hpp"
#include "vecto/core/light_rays.hpp"
#include "vecto/core/shadow_space.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/fx_graph_compile.hpp"
#include "slice_effect_evaluation.hpp"
#include "rain_drops_effect_evaluation.hpp"
#include "speed_lines_effect_evaluation.hpp"
#include "halftone_effect_evaluation.hpp"
#include "lens_flare_effect_evaluation.hpp"
#include "vignette_effect_evaluation.hpp"
#include "crosshatch_motion.hpp"
#include "coordinate_space_evaluation.hpp"
#include "effector_field_evaluator.hpp"
#include "effect_field_raster.hpp"
#include "effect_field_map_cache.hpp"
#include "fx_pass_fields.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace vecto::core {

namespace {
bool unsupported_path_material(const AppearanceEntry& entry) noexcept {
  return entry.path_length_material && entry.path_length_material->enabled &&
      entry.path_length_material->kind == PathLengthMaterialKind::unknown;
}

Rect stroke_bounds(const DrawItem& item, double half_width) noexcept {
  if (!item.path) return item.transformed_bounds;
  const auto& bounds = item.path->bounds;
  // Canonical open horizontal/vertical contours legitimately have a zero
  // geometry extent. Do not let Rect::empty() suppress their Stroke bounds.
  const Rect expanded{bounds.x - half_width, bounds.y - half_width,
                      bounds.width + half_width * 2.0,
                      bounds.height + half_width * 2.0};
  return transformed_bounds(expanded, item.world_matrix);
}

}  // namespace

std::vector<EvaluatedAppearanceEntry> resolve_appearance(
    const Document& document, const Uuid& owner,
    std::optional<EvaluationWarning>* warning) {
  std::vector<EvaluatedAppearanceEntry> result;
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return result;
  for (const auto& entry : appearance->base_entries) {
    if (!entry.enabled || entry.opacity <= 0.0) continue;
    if ((entry.kind == AppearanceEntryKind::fill &&
         entry.material.type == FillMaterialType::unknown) ||
        unsupported_path_material(entry)) {
      if (warning && !*warning)
        *warning = EvaluationWarning{entry.id, "Unsupported fill material type '" +
            entry.material.type_discriminator + "' is preserved as disabled transparent", false};
      continue;
    }
    result.push_back(evaluate_appearance_entry(entry, std::nullopt, {}));
  }
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    if (!tag) {
      if (warning && !*warning)
        *warning = EvaluationWarning{owner, "Appearance references a missing Style tag", false};
      continue;
    }
    const auto* definition = document.appearance.find_style_definition(tag->definition);
    if (!definition) {
      if (warning && !*warning)
        *warning = EvaluationWarning{tag->id,
            "Style tag references a missing definition and contributes no appearance", false};
      continue;
    }
    if (!tag->enabled) continue;
    for (const auto& entry : definition->entries) {
      if (!entry.enabled || entry.opacity <= 0.0) continue;
      if ((entry.kind == AppearanceEntryKind::fill &&
           entry.material.type == FillMaterialType::unknown) ||
          unsupported_path_material(entry)) {
        if (warning && !*warning)
          *warning = EvaluationWarning{entry.id,
              "Unsupported material is preserved as disabled transparent", false};
        continue;
      }
      result.push_back(evaluate_appearance_entry(entry, tag->id, definition->id));
    }
  }
  return result;
}

namespace {

// Set Appearance (docs/features/node-graphs.md): a marked member of graph geometry is drawn with
// its node's fills, its strokes or both in place of the owner's. The other half, and a mark
// whose node is gone, keep the owner's entries. Fills stay below strokes when the two halves
// come from different stacks; one node's own stack keeps its order.
//
// A mark can also name another object (Object Properties · Geometry with Source Look): that half
// then draws with the object's own fills and strokes, Style tags included, read here so the look
// stays linked to it.
void replace_graph_member_appearance(const Document& document, const Uuid& owner, const DrawItem& item,
                                     std::vector<EvaluatedAppearanceEntry>& program,
                                     std::optional<EvaluationWarning>* warning) {
  const auto* fills = graph_appearance_member(document, owner, item.graph_fill_appearance);
  const auto* strokes = graph_appearance_member(document, owner, item.graph_stroke_appearance);
  const auto source_object = [&](const EffectEntry* member, const Uuid& mark) {
    return !member && !mark.empty() && mark != owner && document.appearance.appearance_of(mark);
  };
  const bool source_fills = source_object(fills, item.graph_fill_appearance);
  const bool source_strokes = source_object(strokes, item.graph_stroke_appearance);
  if (!fills && !strokes && !source_fills && !source_strokes) return;
  const auto replaced = [&](AppearanceEntryKind kind) {
    return kind == AppearanceEntryKind::fill ? fills || source_fills : strokes || source_strokes;
  };
  std::erase_if(program, [&](const EvaluatedAppearanceEntry& entry) { return replaced(entry.kind); });
  const auto usable = [](const AppearanceEntry& entry) {
    return entry.enabled &&
        !(entry.kind == AppearanceEntryKind::fill && entry.material.type == FillMaterialType::unknown) &&
        !unsupported_path_material(entry);
  };
  std::vector<EvaluatedAppearanceEntry> result;
  // The shape's own values replace those of the node's first fill and first stroke, drawn or
  // not, so a hidden first entry does not hand them to the next one.
  const auto* values = item.graph_appearance_values.get();
  const auto first_of = [](const EffectEntry& member, AppearanceEntryKind kind) -> const AppearanceEntry* {
    const auto found = std::ranges::find(member.rasterize_appearance, kind, &AppearanceEntry::kind);
    return found == member.rasterize_appearance.end() ? nullptr : &*found;
  };
  const auto* first_fill = values && fills ? first_of(*fills, AppearanceEntryKind::fill) : nullptr;
  const auto* first_stroke = values && strokes ? first_of(*strokes, AppearanceEntryKind::stroke) : nullptr;
  const auto append = [&](const EffectEntry& member, AppearanceEntryKind kind, bool every_kind) {
    for (const auto& entry : member.rasterize_appearance) {
      if (!every_kind && entry.kind != kind) continue;
      const bool fill = &entry == first_fill;
      const bool stroke = &entry == first_stroke;
      // A wired Fill Opacity decides whether the first fill draws at all.
      const double opacity = fill && values->fill_opacity ? *values->fill_opacity : entry.opacity;
      if (!usable(entry) || opacity <= 0.0) continue;
      // A wired Stroke Width of zero draws no stroke; the renderer would hairline it.
      if (stroke && values->stroke_width && *values->stroke_width <= 0.0) continue;
      auto evaluated = evaluate_appearance_entry(entry, std::nullopt, owner);
      evaluated.opacity = opacity;
      if (fill && values->fill_color) evaluated.color = *values->fill_color;
      if (stroke && values->stroke_color) evaluated.color = *values->stroke_color;
      if (stroke && values->stroke_width) evaluated.stroke_width = *values->stroke_width;
      result.push_back(std::move(evaluated));
    }
  };
  const auto append_kept = [&](AppearanceEntryKind kind) {
    for (auto& entry : program)
      if (entry.kind == kind) result.push_back(std::move(entry));
  };
  const auto append_source = [&](const Uuid& object, AppearanceEntryKind kind, bool every_kind) {
    for (auto& entry : resolve_appearance(document, object, warning))
      if (every_kind || entry.kind == kind) result.push_back(std::move(entry));
  };
  if (fills && fills == strokes) {
    append(*fills, AppearanceEntryKind::fill, true);
  } else if (source_fills && source_strokes && item.graph_fill_appearance == item.graph_stroke_appearance) {
    append_source(item.graph_fill_appearance, AppearanceEntryKind::fill, true);
  } else {
    if (fills) append(*fills, AppearanceEntryKind::fill, false);
    else if (source_fills) append_source(item.graph_fill_appearance, AppearanceEntryKind::fill, false);
    else append_kept(AppearanceEntryKind::fill);
    if (strokes) append(*strokes, AppearanceEntryKind::stroke, false);
    else if (source_strokes) append_source(item.graph_stroke_appearance, AppearanceEntryKind::stroke, false);
    else append_kept(AppearanceEntryKind::stroke);
  }
  program = std::move(result);
}

}  // namespace

std::vector<EvaluatedStyleProgram> resolve_style_effects(
    const Document& document, const Uuid& owner,
    std::optional<EvaluationWarning>* warning) {
  std::vector<EvaluatedStyleProgram> result;
  const auto* appearance = document.appearance.appearance_of(owner);
  if (appearance) for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!tag || !definition || !tag->enabled) continue;
    // Parameters this object's FX Graphs drive apply to its own copy of the Style.
    std::optional<StyleDefinitionIntent> driven;
    if (const auto overrides = document.fx_graph_overrides(owner); !overrides.empty())
      if ((driven = fx_graph_overridden_definition(*definition, overrides))) definition = &*driven;
    EvaluatedStyleProgram style{tag->id, definition->id};
    for (const auto& entry : definition->entries) {
      if (!entry.enabled || entry.opacity <= 0.0) continue;
      if ((entry.kind == AppearanceEntryKind::fill &&
           entry.material.type == FillMaterialType::unknown) ||
          unsupported_path_material(entry)) {
        if (warning && !*warning)
          *warning = EvaluationWarning{entry.id, "Unsupported fill material type '" +
              entry.material.type_discriminator + "' is preserved as disabled transparent", false};
        continue;
      }
      style.entries.push_back(evaluate_appearance_entry(entry, tag->id, definition->id));
    }
    for (const auto& effect : definition->effects) {
      EvaluatedEffect evaluated;
      copy_effect_settings(evaluated, effect);
      evaluated.tag = tag->id;
      evaluated.definition = definition->id;
      if (effect.type == EffectType::unknown) {
        evaluated.enabled = false;
        evaluated.warning = "Unsupported effect type '" + effect.type_discriminator +
            "' is preserved as disabled pass-through";
      } else if (effect.blur_radius > 1.0e6 / 3.0 ||
                 effect.directional_distance > 1.0e6 / 3.0 ||
                 effect.radial_blur_distance > 1.0e6 ||
                 effect.path_blur_distance > 1.0e6 ||
                 effect.path_blur_radius > 1.0e6 || effect.spread_radius > 1.0e6 ||
                 std::abs(effect.shadow_offset.x) > 1.0e6 ||
                 std::abs(effect.shadow_offset.y) > 1.0e6) {
        evaluated.warning =
            "Effect footprint exceeds the backend limit and is clamped to 1000000 document units";
      }
      if (evaluated.warning && warning && !*warning)
        *warning = EvaluationWarning{effect.id, *evaluated.warning, false};
      style.effects.push_back(std::move(evaluated));
    }
    // FX Graph schedules; graph members take their palettes from the graph's wiring.
    compile_fx_graphs(*definition, style.effects);
    bind_fx_graph_pass_values(*definition, document.fx_graph_overrides(owner), style.effects);
    std::unordered_set<std::string> graphs;
    for (const auto& effect : style.effects)
      if (effect.type == EffectType::fx_graph) graphs.insert(effect.effect.text());
    // Palette selection is branch-local and uses the nearest preceding enabled source.
    // Fuse adjacent Palette -> Dither so Dither receives the original tones.
    for (std::size_t i = 0; i < style.effects.size(); ++i) {
      auto& d = style.effects[i];
      if (!d.enabled || d.type != EffectType::dither || d.dither.color_mode != DitherColorMode::palette) continue;
      if (d.group && graphs.contains(d.group->text())) continue;
      bool adjacent = true;
      for (std::size_t j = i; j-- > 0;) {
        auto& p = style.effects[j];
        if (!p.enabled || p.group != d.group) continue;
        if (p.type == EffectType::color_palette) {
          d.palette = p.palette; d.palette_available = true;
          p.palette_source_only = p.palette_source_only || adjacent;
          break;
        }
        adjacent = false;
      }
    }
    if (auto message = prepare_fx_repeat_passes(style.effects); message && warning && !*warning)
      *warning = EvaluationWarning{tag->id, std::move(*message), false};
    result.push_back(std::move(style));
  }
  // An object graph's image part draws in place of the fill and stroke (procedural-materials.md 4.3).
  insert_graph_image_program(document, owner, result, warning);
  append_mask_object_programs(document, owner, result, warning);
  return result;
}

double effect_support_radius(double public_radius) noexcept {
  return std::min(1.0e6, std::max(0.0, public_radius) * 3.0);
}

#include "transform_effect_bounds.inc"
#include "morphology_effect_bounds.inc"
#include "lens_blur_bounds.inc"
bool has_effect_opacity(const EvaluatedEffect& effect) noexcept {
  return effect.opacity > 0 || std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
    return map.property == "opacity" && map.support_maximum > 0;
  });
}
Rect merge_front_bounds(Rect front, const EvaluatedEffect& merge, AffineTransform matrix) noexcept {
  return transform_effect_bounds(front, merge, matrix);
}

Rect effect_visual_bounds(Rect input, const EvaluatedEffect& effect,
                          AffineTransform matrix) noexcept {
  if (effect.branch_uncomposited) {
    auto raw = effect; raw.branch_uncomposited = false; raw.opacity = 1;
    return effect_visual_bounds(input, raw, matrix);
  }
  if (effect.type == EffectType::fx_reference && effect.enabled && has_effect_opacity(effect))
    return united(input, transformed_bounds(effect.fx_reference_bounds, matrix));
  // Rasterize and Object Image draw their source over their (empty) input
  // (procedural-materials.md 4.4): its owner-local extent.
  if (object_graph_source_effect(effect.type))
    return effect.enabled && has_effect_opacity(effect) && !effect.image_source_bounds.empty()
        ? united(input, transformed_bounds(effect.image_source_bounds, matrix)) : input;
  if (input.empty() || !effect.enabled || !has_effect_opacity(effect) || effect.type == EffectType::unknown) return input;
  // A stored frame covers the upstream result it replaces (owner-local raster bounds).
  if (effect.type == EffectType::fx_baker)
    return effect.baked ? united(input, matrix == AffineTransform{} ? effect.baked->bounds : transformed_bounds(effect.baked->bounds, matrix)) : input;
  // Combine Channels covers the union of its inputs, which a graph walk passes in (4.4).
  if (effect.type == EffectType::combine_channels) return input;
  if (effect.type == EffectType::display || effect.type == EffectType::crosshatch || effect.type == EffectType::flow_blur || effect.type == EffectType::compression_cleanup || effect.type == EffectType::inner_shadow || effect.type == EffectType::inner_glow) return input;
  // Protect Alpha keeps the input's alpha, so a blur adds no coverage beyond its input.
  if (effect.blur_protect_alpha && effect_category(effect.type) == EffectCategory::blur) return input;
  if (effect.type == EffectType::spectral_refraction) {
    // Bound total travel in every document-space direction, including after
    // refraction under nonuniform owner transforms. Never reposition the rig.
    auto result = input;
    const double xx = matrix.a * matrix.a + matrix.b * matrix.b, yy = matrix.c * matrix.c + matrix.d * matrix.d;
    const double scale = std::sqrt(.5 * (xx + yy + std::hypot(xx - yy, 2 * (matrix.a * matrix.c + matrix.b * matrix.d))));
    for (const auto& light : effect.spectral_refraction.lights) if (light.enabled && light.intensity > 0 && light.color.alpha > 0) {
      const auto center = transform_point(matrix, {light.x, light.y});
      const double reach = scale * (effect.spectral_refraction.distance + light.width * .5) + 2;
      result = united(result, {center.x - reach, center.y - reach, 2 * reach, 2 * reach});
    }
    return result;
  }
  if (effect.type == EffectType::transform) return transform_effect_bounds(input, effect, matrix);
  if (effect.type == EffectType::lens_distortion) return lens_distortion_effect_bounds(input, effect, matrix);
  if (effect.type == EffectType::swirl) return swirl_effect_bounds(input, effect, matrix);
  if (effect.type == EffectType::corner_pin) return corner_pin_effect_bounds(input, effect, matrix);
  if (effect.type == EffectType::erode_dilate) return morphology_effect_bounds(input, effect, matrix);
  if (effect.type == EffectType::stroke) {
    // Outside strokes reach Size past the silhouette, centered ones half of it,
    // plus one unit for the antialiased outer edge; Inside stays within the input.
    if (effect.stroke.position == StrokeFxPosition::inside) return input;
    double reach = std::max(0.0, effect.stroke.size);
    for (const auto& map : effect.parameter_maps)
      if (map.property == "stroke.size") reach = std::max(0.0, map.support);
    if (effect.stroke.position == StrokeFxPosition::center) reach *= 0.5;
    reach = std::min(reach + 1.0, 1.0e6);
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::distance) {
    // Every Side reads and writes Distance past the silhouette: Outside and Both
    // draw their ramp there, and Inside needs edges up to Distance away, so a
    // wrapped Pattern tile reaches across its edges. Fields grow it to their largest value.
    double reach = std::max(0.0, effect.distance.distance);
    for (const auto& map : effect.parameter_maps)
      if (map.property == "distance.distance") reach = std::max(reach, map.support);
    reach = std::min(reach + 1.0, 1.0e6);
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::curvature) {
    // The output keeps the input's coverage, but its smoothing reads 3 x Radius past
    // the silhouette, so a wrapped Pattern tile reaches that far across its edges.
    double radius = std::max(0.0, effect.curvature.radius);
    for (const auto& map : effect.parameter_maps)
      if (map.property == "curvature.radius") radius = std::max(radius, map.support);
    const double reach = std::min(3 * radius + 1.0, 1.0e6);
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::reaction_diffusion) {
    // Tone seeds stay inside the source alpha; Shape seeds grow outward at most
    // the fastest front speed per step, at the largest Scale a Field can reach.
    const auto& settings = effect.reaction_diffusion;
    if (settings.mode == ReactionDiffusionMode::live) {
      // Live growth stops at Spread beyond the source; a frozen capture keeps its own region.
      auto bounds = input;
      if (settings.seed == ReactionDiffusionSeed::shape) {
        double spread = settings.spread;
        for (const auto& map : effect.parameter_maps) {
          if (map.property == "reaction_diffusion.spread") spread = std::max(spread, map.support);
        }
        const double x = spread * (std::abs(matrix.a) + std::abs(matrix.c));
        const double y = spread * (std::abs(matrix.b) + std::abs(matrix.d));
        bounds = {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
      }
      if (const auto& frozen = settings.frozen; frozen && settings.seed == ReactionDiffusionSeed::shape) {
        const Rect region{frozen->x, frozen->y, frozen->width / frozen->scale, frozen->height / frozen->scale};
        bounds = united(bounds, transformed_bounds(region, matrix));
      }
      return bounds;
    }
    if (effect.reaction_diffusion.seed != ReactionDiffusionSeed::shape) return input;
    double evolution = effect.reaction_diffusion.evolution;
    double scale = effect.reaction_diffusion.scale;
    for (const auto& map : effect.parameter_maps) {
      if (map.property == "reaction_diffusion.evolution") evolution = std::max(evolution, map.support);
      if (map.property == "reaction_diffusion.scale") scale = std::max(scale, map.support);
    }
    const double reach = reaction_diffusion_reach(evolution, scale);
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::lenia) {
    // Creatures leave the source: Live stops at Spread, Timeline at the furthest a front or
    // the Flow can carry them after Evolution steps. A frozen capture keeps its own region.
    const auto& settings = effect.lenia;
    const auto largest = [&](std::string_view property, double base) {
      for (const auto& map : effect.parameter_maps) {
        if (map.property == property) base = std::max(base, map.support);
      }
      return base;
    };
    double reach = 0;
    if (settings.wrap_edges) {
      // Wrap Edges: the creatures stay inside the artwork's bounds.
    } else if (settings.mode == ReactionDiffusionMode::live) {
      reach = largest("lenia.spread", settings.spread);
    } else {
      // Scale Fields only shrink creatures, so the base Scale bounds the reach.
      reach = lenia_reach(largest("lenia.evolution", settings.evolution), settings.scale,
          largest("lenia.flow_strength", std::abs(settings.flow_strength)), settings.speed);
    }
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    Rect bounds{input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
    if (const auto& frozen = settings.frozen; frozen && settings.mode == ReactionDiffusionMode::live) {
      const Rect region{frozen->x, frozen->y, frozen->width / frozen->scale, frozen->height / frozen->scale};
      bounds = united(bounds, transformed_bounds(region, matrix));
    }
    return bounds;
  }
  if (effect.type == EffectType::sdf_blend) {
    double distance = effect.sdf_blend.distance, strength = effect.sdf_blend.strength;
    for (const auto& map : effect.parameter_maps) {
      if (map.property == "sdf_blend.distance") distance = std::max(map.support, map.support_maximum);
      if (map.property == "sdf_blend.strength") strength = std::max(map.support, map.support_maximum);
    }
    const double reach = sdf_blend_support(distance, strength);
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c)), y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::ink_lines) {
    double width = effect.ink_lines.width;
    for (const auto& map : effect.parameter_maps)
      if (map.property == "ink_lines.width") width = std::max(map.support, map.support_maximum);
    const double reach = ink_lines_reach(effect.ink_lines, width);
    const double x = reach * (std::abs(matrix.a) + std::abs(matrix.c)), y = reach * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::lens_blur) return lens_blur_bounds(input, effect, matrix);
#include "temporal_shift_bounds.inc"
#include "datamosh_bounds.inc"
  if (effect.type == EffectType::bevel_emboss) {
    if (!bevel_has_outer(effect.bevel.mode)) return input;
    const bool separate=bevel_spans_outline(effect.bevel.mode) && effect.bevel.separate_outer;
    double width=separate?effect.bevel.outer_width:effect.bevel.width;
    const auto property=separate?"bevel.outer_width":"bevel.width";
    for (const auto& map:effect.parameter_maps) if (map.property==property) width=map.support;
    if (effect.bevel.corner==BevelCorner::miter) width*=effect.bevel.miter_limit;
    const double x=width*(std::abs(matrix.a)+std::abs(matrix.c));
    const double y=width*(std::abs(matrix.b)+std::abs(matrix.d));
    return {input.x-x,input.y-y,input.width+2*x,input.height+2*y};
  }
  if (effect.type == EffectType::slice) {
    return effect.slice.strength>0 && effect.slice.edge==SliceEdge::free_pieces
        ? united(input,transformed_bounds(effect.slices.output_bounds,matrix)) : input;
  }
  if (effect.type == EffectType::coordinate_space)
    return effect.coordinate_mesh.vertices.empty() ? input :
        united(input, transformed_bounds(effect.coordinate_mesh.output_bounds, matrix));
#include "light_rays_bounds.inc"
  if (effect.type == EffectType::noise_deform) {
    // A Field on Amount X/Y bounds the displacement by its sampled support.
    double local_x = std::abs(effect.noise_deform_amount.x);
    double local_y = std::abs(effect.noise_deform_amount.y);
    for (const auto& map : effect.parameter_maps) {
      if (map.property == "noise_deform_amount_x") local_x = map.support;
      if (map.property == "noise_deform_amount_y") local_y = map.support;
    }
    const double x = std::abs(matrix.a) * local_x +
        std::abs(matrix.c) * local_y;
    const double y = std::abs(matrix.b) * local_x +
        std::abs(matrix.d) * local_y;
    return {input.x - x, input.y - y, input.width + 2.0 * x,
            input.height + 2.0 * y};
  }
  if (std::ranges::any_of(effect.parameter_maps, [](const auto& map) { return map.property != "opacity"; })) {
    double support = 0, offset_x = 0, offset_y = 0;
    for (const auto& map : effect.parameter_maps) {
      if (map.property == "blur_radius" || map.property == "directional_distance")
        support += effect.type == EffectType::exponential_glow ? 12 * map.support : effect.type == EffectType::streaks ? 1.5 * map.support + 2.55 * effect.streaks_spacing * effect.streaks_width :
            is_highlight_effect(effect.type) ? 6 * map.support : effect_support_radius(map.support);
      else if (map.property == "radial_blur_distance" || map.property == "path_blur_distance" ||
               map.property == "path_blur_radius" || map.property == "chromatic_aberration_distance" ||
               map.property == "spread_radius")
        support += map.support;
      else if (map.property == "shadow_x") offset_x = map.support;
      else if (map.property == "shadow_y") offset_y = map.support;
    }
    // Angular fields can point anywhere, so bound both transformed local axes.
    const auto offset_matrix = compose(matrix, effect.shadow_offset_basis);
    const double x = support * (std::abs(matrix.a) + std::abs(matrix.c)) +
        offset_x * std::abs(offset_matrix.a) + offset_y * std::abs(offset_matrix.c);
    const double y = support * (std::abs(matrix.b) + std::abs(matrix.d)) +
        offset_x * std::abs(offset_matrix.b) + offset_y * std::abs(offset_matrix.d);
    return {input.x - x, input.y - y, input.width + 2*x, input.height + 2*y};
  }
  if (effect.type == EffectType::projected_shadow) {
    const auto world_to_owner = inverse(matrix);
    if (!world_to_owner || effect.projected_length <= 0) return input;
    const auto source = effect.projected_source_bounds.empty()
        ? transformed_bounds(input, *world_to_owner) : effect.projected_source_bounds;
    return united(input, transformed_bounds(projected_shadow_layout(effect, source).bounds(), matrix));
  }
  if (effect.type == EffectType::echo || effect.type == EffectType::motion_blur) {
    for (const auto& sample : effect.echo_samples)
      input = united(input, transformed_bounds(sample.owner_bounds, matrix));
    for (const auto& layer : effect.motion_blur_layers)
      for (const auto& sample : layer)
        input = united(input, transformed_bounds(sample.owner_bounds, matrix));
    return input;
  }
  // Speed Lines fill their frame (the Artboard by default) around the input.
  if (effect.type == EffectType::speed_lines)
    return effect.speed_lines_geometry.geometry && !effect.speed_lines_geometry.frame.empty()
        ? united(input, transformed_bounds(effect.speed_lines_geometry.frame, matrix)) : input;
  // Lens Flare covers the owning artboard around the input.
  if (effect.type == EffectType::lens_flare)
    return effect.lens_flare_render.data && !effect.lens_flare_render.data->owner_frame.empty()
        ? united(input, transformed_bounds(effect.lens_flare_render.data->owner_frame, matrix)) : input;
  if (effect.type == EffectType::high_pass || effect.type == EffectType::film_grain ||
      effect.type == EffectType::color_simplify || effect.type == EffectType::remove_small_details ||
      effect.type == EffectType::flood_fill ||
      effect.type == EffectType::mosaic || effect.type == EffectType::edge_smoothing || effect.type == EffectType::light_wrap || effect.type == EffectType::tone ||
      effect.type == EffectType::refine_matte || effect.type == EffectType::dither ||
      effect.type == EffectType::round_corners ||  // Output stays within the input bounds.
      effect.type == EffectType::pixelate ||
      effect_category(effect.type) == EffectCategory::color) return input;
  if (effect.type == EffectType::halftone) {
    // Edge cells may draw marks up to four cells wide (Mark Size up to 400%) plus jitter.
    const double local = effect.halftone.spacing * 3;
    const double x = local * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = local * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::neighborhood_filter) {
    if (effect.neighborhood.strength == 0) return input;
    const auto& n = effect.neighborhood;
    const double radians = n.direction * std::numbers::pi / 180.;
    const double radius = (neighborhood_width(n.size) / 2) * n.distance;
    const double local = radius * (std::abs(std::cos(radians)) + std::abs(std::sin(radians)));
    const double x = local * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = local * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2 * x, input.height + 2 * y};
  }
  if (effect.type == EffectType::chromatic_aberration) {
    const double radians = effect.chromatic_aberration_angle *
        std::numbers::pi / 180.0;
    const Point local{std::cos(radians) * effect.chromatic_aberration_distance,
                      std::sin(radians) * effect.chromatic_aberration_distance};
    const Point support{matrix.a * local.x + matrix.c * local.y,
                        matrix.b * local.x + matrix.d * local.y};
    const double x = std::abs(support.x), y = std::abs(support.y);
    return {input.x - x, input.y - y, input.width + 2.0 * x,
            input.height + 2.0 * y};
  }
  if (effect.type == EffectType::radial_blur) {
    const double support = std::min(1.0e6, effect.radial_blur_distance);
    const double x = support * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = support * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2.0 * x,
            input.height + 2.0 * y};
  }
  if (effect.type == EffectType::path_blur) {
    const double support = effect.path_blur_strength > 0.0
        ? std::min(1.0e6, std::abs(effect.path_blur_distance) +
                              effect.path_blur_radius) : 0.0;
    const double x = support * (std::abs(matrix.a) + std::abs(matrix.c));
    const double y = support * (std::abs(matrix.b) + std::abs(matrix.d));
    return {input.x - x, input.y - y, input.width + 2.0 * x,
            input.height + 2.0 * y};
  }
  if (effect.type == EffectType::directional_blur) {
    const double radians = effect.directional_angle * std::numbers::pi / 180.0;
    const Point local{std::cos(radians) * effect_support_radius(effect.directional_distance),
                      std::sin(radians) * effect_support_radius(effect.directional_distance)};
    const Point support{matrix.a * local.x + matrix.c * local.y,
                        matrix.b * local.x + matrix.d * local.y};
    const double x = std::abs(support.x), y = std::abs(support.y);
    return {input.x - x, input.y - y, input.width + 2.0 * x,
            input.height + 2.0 * y};
  }
  const double spread = effect.type == EffectType::gaussian_blur
      ? 0.0 : std::min(1.0e6, effect.spread_radius);
  const double support = (effect.type == EffectType::exponential_glow ? 12 * effect.blur_radius : effect.type == EffectType::streaks ? 1.5 * effect.blur_radius + 2.55 * effect.streaks_spacing * effect.streaks_width :
      is_highlight_effect(effect.type) ? 6 * effect.blur_radius : effect_support_radius(effect.blur_radius)) + spread;
  const double expand_x = support * (std::abs(matrix.a) + std::abs(matrix.c));
  const double expand_y = support * (std::abs(matrix.b) + std::abs(matrix.d));
  if (effect.type == EffectType::gaussian_blur ||
      effect.type == EffectType::outer_glow || is_radiance_effect(effect.type))
    return {input.x - expand_x, input.y - expand_y,
            input.width + 2.0 * expand_x, input.height + 2.0 * expand_y};
  const auto local_offset = transform_point(effect.shadow_offset_basis, {
      std::clamp(effect.shadow_offset.x, -1.0e6, 1.0e6),
      std::clamp(effect.shadow_offset.y, -1.0e6, 1.0e6)});
  const Point offset{matrix.a * local_offset.x + matrix.c * local_offset.y,
                     matrix.b * local_offset.x + matrix.d * local_offset.y};
  const Rect shadow{input.x + offset.x - expand_x, input.y + offset.y - expand_y,
                    input.width + 2.0 * expand_x, input.height + 2.0 * expand_y};
  // Spread dilates the alpha at the source position before the offset moves it,
  // so the raster must also hold the spread around the unshifted input.
  const double spread_x = spread * (std::abs(matrix.a) + std::abs(matrix.c));
  const double spread_y = spread * (std::abs(matrix.b) + std::abs(matrix.d));
  const Rect spread_source{input.x - spread_x, input.y - spread_y,
                           input.width + 2.0 * spread_x, input.height + 2.0 * spread_y};
  return united(spread_source, shadow);
}

double stroke_outward_extent(const EvaluatedAppearanceEntry& entry) noexcept {
  double maximum_multiplier = 1.0;
  for (const auto& knot : entry.stroke_width_profile)
    maximum_multiplier = std::max({maximum_multiplier, knot.left, knot.right});
  for (const auto& modulation : entry.stroke_width_modulations)
    maximum_multiplier *= modulation->maximum;
  if (entry.stroke_alignment == StrokeAlignment::inside) return 0.0;
  const double radius = entry.stroke_width * maximum_multiplier *
      (entry.stroke_alignment == StrokeAlignment::outside ? 1.0 : 0.5);
  // Sharp glyph joins can extend far beyond half the stroke width. Both the
  // old and new repaint bounds must include those tips during a width scrub.
  double extension = entry.stroke_join == StrokeJoin::miter
      ? std::max(1.0, entry.miter_limit) : 1.0;
  if (entry.stroke_cap == StrokeCap::square)
    extension = std::max(extension, std::sqrt(2.0));
  if (entry.brush_family != BrushFamily::none) {
    // The largest value a channel reaches; Size varies by a fraction of itself.
    const auto maximum=[&](std::size_t channel,double base,double limit,bool relative=false) {
      const auto& m=entry.brush_behavior.get().mappings[channel];
      const double top=m.control==BrushControl::none ? base : std::max(m.minimum,m.maximum);
      return std::min(limit,relative ? top*(1+m.variation_plus) : top+m.variation_plus);
    };
    const double scatter=maximum(kBrushScatterXChannel,entry.brush_scatter_x,10)+maximum(kBrushScatterYChannel,entry.brush_scatter,10);
    const double size=maximum(kBrushSizeChannel,1,10,true);
    extension = std::max(extension, 2.0*size + 2.0*scatter);
    for (const auto& shape : entry.brush_art) for (const auto& contour : shape.contours) for (const auto point : contour)
      extension = std::max(extension, 2.0 * size * std::hypot(point.x, point.y) + 2.0 * scatter);
  }
  return radius * extension;
}

double stroke_outward_extent(const EvaluatedAppearanceLayer& layer) noexcept {
  EvaluatedAppearanceEntry stroke;
  stroke.stroke_width = layer.stroke_width;
  stroke.stroke_cap = layer.stroke_cap;
  stroke.stroke_alignment = layer.stroke_alignment;
  stroke.stroke_join = layer.stroke_join;
  stroke.miter_limit = layer.miter_limit;
  return stroke_outward_extent(stroke);
}

std::vector<EvaluatedPathBlurSegment> flatten_path_blur_source(
    const CanonicalPath& path, AffineTransform transform,
    EvaluationQuality quality) {
  std::vector<EvaluatedPathBlurSegment> dense;
  Point cursor{}, first{};
  bool active{};
  const int curve_samples = quality == EvaluationQuality::interactive ? 8 :
      quality == EvaluationQuality::preview ? 16 : 24;
  const auto vector_to_target = [&](Point value) {
    return Point{transform.a * value.x + transform.c * value.y,
                 transform.b * value.x + transform.d * value.y};
  };
  const auto normalized = [](Point value, Point fallback) {
    double length = std::hypot(value.x, value.y);
    if (length <= 1.0e-9) { value = fallback; length = std::hypot(value.x, value.y); }
    return length <= 1.0e-9 ? Point{1.0, 0.0}
                            : Point{value.x / length, value.y / length};
  };
  const auto append = [&](Point from, Point to, Point tangent_from,
                          Point tangent_to) {
    const Point mapped_from = transform_point(transform, from);
    const Point mapped_to = transform_point(transform, to);
    const Point chord{mapped_to.x - mapped_from.x, mapped_to.y - mapped_from.y};
    if (chord.x == 0.0 && chord.y == 0.0) return;
    dense.push_back({mapped_from, mapped_to,
                     normalized(vector_to_target(tangent_from), chord),
                     normalized(vector_to_target(tangent_to), chord)});
  };
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) {
      cursor = first = element.points[0]; active = true;
    } else if (element.verb == PathVerb::line && active) {
      const Point end = element.points[0];
      const Point tangent{end.x - cursor.x, end.y - cursor.y};
      append(cursor, end, tangent, tangent); cursor = end;
    } else if (element.verb == PathVerb::quadratic && active) {
      const Point start = cursor, control = element.points[0], end = element.points[1];
      Point previous = start;
      for (int sample = 1; sample <= curve_samples; ++sample) {
        const double t0 = static_cast<double>(sample - 1) / curve_samples;
        const double t1 = static_cast<double>(sample) / curve_samples;
        const double u = 1.0 - t1;
        const Point point{u*u*start.x + 2*u*t1*control.x + t1*t1*end.x,
                          u*u*start.y + 2*u*t1*control.y + t1*t1*end.y};
        const auto tangent = [&](double t) {
          return Point{2.0*((1.0-t)*(control.x-start.x) + t*(end.x-control.x)),
                       2.0*((1.0-t)*(control.y-start.y) + t*(end.y-control.y))};
        };
        append(previous, point, tangent(t0), tangent(t1)); previous = point;
      }
      cursor = end;
    } else if (element.verb == PathVerb::cubic && active) {
      const Point start = cursor, c1 = element.points[0], c2 = element.points[1],
                  end = element.points[2];
      Point previous = start;
      for (int sample = 1; sample <= curve_samples; ++sample) {
        const double t0 = static_cast<double>(sample - 1) / curve_samples;
        const double t1 = static_cast<double>(sample) / curve_samples, u = 1.0 - t1;
        const Point point{u*u*u*start.x + 3*u*u*t1*c1.x + 3*u*t1*t1*c2.x + t1*t1*t1*end.x,
                          u*u*u*start.y + 3*u*u*t1*c1.y + 3*u*t1*t1*c2.y + t1*t1*t1*end.y};
        const auto tangent = [&](double t) {
          const double inverse = 1.0 - t;
          return Point{3*inverse*inverse*(c1.x-start.x) +
                           6*inverse*t*(c2.x-c1.x) + 3*t*t*(end.x-c2.x),
                       3*inverse*inverse*(c1.y-start.y) +
                           6*inverse*t*(c2.y-c1.y) + 3*t*t*(end.y-c2.y)};
        };
        append(previous, point, tangent(t0), tangent(t1)); previous = point;
      }
      cursor = end;
    } else if (element.verb == PathVerb::close && active) {
      const Point tangent{first.x - cursor.x, first.y - cursor.y};
      append(cursor, first, tangent, tangent); cursor = first;
    }
  }
  const std::size_t budget = quality == EvaluationQuality::interactive ? 24U :
      quality == EvaluationQuality::preview ? 48U : 64U;
  if (dense.size() <= budget) return dense;
  struct Run final {
    std::size_t begin;
    std::size_t end;
  };
  std::vector<Run> runs;
  for (std::size_t begin = 0; begin < dense.size();) {
    std::size_t end = begin + 1;
    while (end < dense.size() &&
           dense[end - 1].to.x == dense[end].from.x &&
           dense[end - 1].to.y == dense[end].from.y)
      ++end;
    runs.push_back({begin, end});
    begin = end;
  }
  // Every disconnected run needs at least one real segment.
  if (runs.size() > budget) return {};
  const std::size_t extra_budget = budget - runs.size();
  const std::size_t extra_segments = dense.size() - runs.size();
  std::size_t preceding_extra = 0;
  std::vector<EvaluatedPathBlurSegment> reduced;
  reduced.reserve(budget);
  for (const auto& run : runs) {
    const std::size_t length = run.end - run.begin;
    const std::size_t next_extra = preceding_extra + length - 1;
    const std::size_t count = 1 + next_extra * extra_budget / extra_segments -
        preceding_extra * extra_budget / extra_segments;
    preceding_extra = next_extra;
    for (std::size_t index = 0; index < count; ++index) {
      const std::size_t begin = run.begin + index * length / count;
      const std::size_t end = run.begin + (index + 1) * length / count - 1;
      reduced.push_back({dense[begin].from, dense[end].to,
                         dense[begin].tangent_from, dense[end].tangent_to});
    }
  }
  return reduced;
}

void bind_path_blur_sources(
    const EvalContext& eval, const Document& document, DrawItem& target, EvaluationQuality quality,
    std::optional<EvaluationWarning>* warning) {
  if (std::ranges::none_of(target.style_program.view(), [](const auto& style) {
        return std::ranges::any_of(style.effects, [](const auto& effect) { return effect.type == EffectType::path_blur; });
      })) return;
  const auto target_inverse = inverse(target.world_matrix);
  for (auto& style : target.style_program) {
    for (auto& effect : style.effects) {
      if (effect.type != EffectType::path_blur) continue;
      effect.path_blur_tap_radius_limit = quality == EvaluationQuality::interactive
          ? 16 : quality == EvaluationQuality::preview ? 64 : 128;
      effect.path_blur_segments.clear();
      const auto fail = [&](std::string message) {
        effect.warning = std::move(message);
        if (warning && !*warning)
          *warning = EvaluationWarning{effect.effect, *effect.warning, false};
      };
      if (!effect.path_blur_source) {
        fail("Path Blur needs a source path");
        continue;
      }
      if (!target_inverse) {
        fail("Path Blur target has a non-invertible transform");
        continue;
      }
      const auto source_path = evaluated_curve_reference(eval, document, *effect.path_blur_source, *target_inverse, quality);
      if (!source_path) {
        fail("Path Blur source has no evaluated path");
        continue;
      }
      effect.path_blur_segments = flatten_path_blur_source(
          *source_path, {}, quality);
      if (effect.path_blur_segments.empty())
        fail("Path Blur source is empty or exceeds the disconnected guide budget");
      else if (effect.warning && effect.warning->starts_with("Path Blur"))
        effect.warning.reset();
    }
  }
}

void bind_path_blur_sources(
    const EvalContext& eval, const Document& document, EvaluatedScene& scene,
    std::optional<EvaluationWarning>* warning) {
  for (auto& item : scene.items)
    bind_path_blur_sources(eval, document, item, scene.quality, warning);
}

#include "projected_shadow_bounds.inc"
#include "transition_source_evaluation.inc"
#include "effect_field_evaluation.inc"
Rect bind_effect_input_bounds(Rect input, std::vector<EvaluatedEffect>& effects, Rect reference) noexcept {
  return traverse_effect_bounds(input, effects, {}, reference);
}
Rect effect_stack_visual_bounds(Rect input, const std::vector<EvaluatedEffect>& effects,
                               AffineTransform matrix) noexcept {
  // Repeating groups track their content in owner space; a world-space walk would add
  // every pass's surface margin again, so map the owner-space result once.
  const auto to_owner = inverse(matrix);
  if (!(matrix == AffineTransform{}) && to_owner &&
      std::ranges::any_of(effects, [](const auto& effect) { return fx_group_repeats(effect); }))
    return united(input, transformed_bounds(
        traverse_effect_bounds(transformed_bounds(input, *to_owner), effects, {}), matrix));
  return traverse_effect_bounds(input, effects, matrix);
}

void update_appearance_visual_bounds(DrawItem& item) {
  bind_shadow_space(item);
  bind_projected_shadow_sources(item);
  Rect painted = item.path && !item.path->elements.empty()
      ? transformed_bounds(item.path->bounds, item.world_matrix)
      : item.transformed_bounds;
  if (item.role == DrawRole::stroke && item.stroke)
    painted = united(painted, stroke_bounds(item, item.stroke->width * 0.5));
  for (const auto& layer : item.appearance_layers.view()) {
    if (!layer.path || layer.path->elements.empty()) continue;
    auto bounds = layer.path->bounds;
    if (layer.kind == AppearanceEntryKind::stroke) {
      const double extent = stroke_outward_extent(layer);
      // Expand before transforming, including zero-axis open contours.
      bounds = {bounds.x - extent, bounds.y - extent,
                bounds.width + 2.0 * extent, bounds.height + 2.0 * extent};
    }
    painted = united(painted, transformed_bounds(
        bounds, compose(item.world_matrix, layer.replay_transform)));
  }
  for (const auto& entry : item.appearance_program.view()) {
    if (entry.tag || entry.kind != AppearanceEntryKind::stroke) continue;
    painted = united(painted, entry.perspective_stroke
        ? transformed_bounds(entry.perspective_stroke->output_bounds, item.world_matrix) : entry.brush_coverage
        ? transformed_bounds(entry.brush_coverage->bounds, item.world_matrix)
        : stroke_bounds(item, stroke_outward_extent(entry)));
  }
  for (const auto& style : item.style_program.view()) {
    for (const auto& entry : style.entries) {
      const Rect entry_bounds = entry.kind == AppearanceEntryKind::stroke
          ? (entry.perspective_stroke ? transformed_bounds(entry.perspective_stroke->output_bounds, item.world_matrix) : entry.brush_coverage ? transformed_bounds(entry.brush_coverage->bounds, item.world_matrix)
                                 : stroke_bounds(item, stroke_outward_extent(entry)))
          : transformed_bounds(item.path ? item.path->bounds : item.local_bounds,
                               item.world_matrix);
      painted = united(painted, entry_bounds);
    }
    painted = effect_stack_visual_bounds(painted, style.effects, item.world_matrix);
  }
  // One document-unit guard covers vector antialiasing. Renderer surfaces add
  // their own device-pixel guard and never use artboard-sized intermediates.
  item.visual_bounds = painted.empty() ? painted : padded(painted, 1.0);
}

void apply_appearance_program(const Document& document, const Uuid& owner,
                              DrawItem& item,
                              std::optional<EvaluationWarning>* warning) {
  const auto previous_program = item.appearance_program;
  const auto previous_styles = item.style_program;
  auto program = resolve_appearance(document, owner, warning);
  if (!item.graph_fill_appearance.empty() || !item.graph_stroke_appearance.empty())
    replace_graph_member_appearance(document, owner, item, program, warning);
  item.appearance_program = std::move(program);
  item.style_program = resolve_style_effects(document, owner, warning);
  const auto previous_mapping = [&](const Uuid& id)
      -> const EvaluatedAppearanceEntry* {
    const auto direct = std::ranges::find(previous_program, id,
                                          &EvaluatedAppearanceEntry::entry);
    if (direct != previous_program.end()) return &*direct;
    for (const auto& style : previous_styles) {
      const auto found = std::ranges::find(style.entries, id,
                                           &EvaluatedAppearanceEntry::entry);
      if (found != style.entries.end()) return &*found;
    }
    return nullptr;
  };
  const auto bind_mapping = [&](EvaluatedAppearanceEntry& entry) {
    if (const auto* previous = previous_mapping(entry.entry)) {
      entry.mapping_bounds = previous->mapping_bounds;
      entry.mapping_world = previous->mapping_world;
      if (material_transport_eligible(entry.material) && material_transport_eligible(previous->material)) {
        entry.material_mesh = previous->material_mesh;
        entry.material_mapping_rebase = previous->material_mapping_rebase;
        entry.material.mapping_transform = compose(entry.material.mapping_transform, entry.material_mapping_rebase);
      }
    } else {
      entry.mapping_bounds = item.local_bounds;
      entry.mapping_world = item.world_matrix;
    }
    if (entry.kind == AppearanceEntryKind::fill &&
        entry.material.type != FillMaterialType::solid &&
        entry.material.type != FillMaterialType::sdf_gradient &&
        entry.material.type != FillMaterialType::curvature &&
        entry.material.type != FillMaterialType::thickness &&
        entry.material.type != FillMaterialType::data_gradient &&
        entry.material.mapping_space == MappingSpace::object_bounds &&
        (entry.mapping_bounds.width == 0.0 || entry.mapping_bounds.height == 0.0) &&
        warning && !*warning) {
      *warning = EvaluationWarning{entry.entry,
          "ObjectBounds material uses the 0.5 fallback for a zero-extent axis", false};
    }
  };
  const auto* pressure_source = document.find_path(owner);
  const auto bind_pressure = [&](EvaluatedAppearanceEntry& entry) {
    if (entry.kind == AppearanceEntryKind::stroke && pressure_source &&
        (entry.stroke_pressure_influence > 0.0 || entry.brush_family != BrushFamily::none))
      entry.source_pressure_profile = pressure_source->pressure_profile;
  };
  for (auto& entry : item.appearance_program) {
    bind_mapping(entry);
    bind_pressure(entry);
  }
  for (auto& style : item.style_program)
    for (auto& entry : style.entries) {
      bind_mapping(entry);
      bind_pressure(entry);
    }
  item.appearance_resolved = true;
  update_appearance_visual_bounds(item);
}

}  // namespace vecto::core
