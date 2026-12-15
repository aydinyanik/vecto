#pragma once

#include "vecto/core/alembic_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/text_effector.hpp"
#include "field_echo_frame.hpp"
#include <algorithm>
#include <functional>
#include <optional>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
// These are clock consumers, not object-type cache permissions. Frame
// invalidation and retained-frame admission must agree about unkeyed motion.

// A Material graph (shader-graph.md) that changes per frame without keys: Time nodes, and Image
// Texture frame ranges (texture_sequence.hpp).
inline bool material_graph_uses_time(const NodeGraphTag& graph) {
  return std::ranges::any_of(graph.nodes, [](const PropertyGraphNode& node) {
    if (graph_node_uses_time(node)) return true;
    if (node.kind != PropertyGraphNodeKind::shader_image_texture ||
        node.texture_source.kind != GraphTextureSourceKind::image) return false;
    const auto* start = graph_shader_value(node, kShaderFrameStart);
    const auto* end = graph_shader_value(node, kShaderFrameEnd);
    return start && end && *start != *end;
  });
}
inline bool time_driven_effector(const EffectorIntent& value) {
  return value.enabled && (value.kind == EffectorKind::sound ||
      (value.kind == EffectorKind::random && value.random_speed != 0.0) ||
      (value.kind == EffectorKind::text &&
        (((text_effector_mode(value, "content.mode") == "random" ||
            (text_effector_mode(value, "content.mode") == "specified" &&
             text_effector_switch(value, "content.randomize"))) &&
           text_effector_number(value, "content.rate") != 0) ||
         (text_effector_switch(value, "caret.enabled") && text_effector_switch(value, "caret.blink")))));
}

// Effects that only read their own input at other frames (Temporal Stability, a
// reference frame, frame-based cleanup, a time shift). Over an input that is the
// same on every frame their result is the same on every frame too.
inline bool input_history_effect(const EffectEntry& effect) {
  return effect.enabled && ((effect.type == EffectType::edge_smoothing && effect.edge_smoothing.temporal_stability>0 &&
        edge_smoothing_parameter_applies(effect.edge_smoothing, "edge_smoothing.temporal_stability")) ||
      (effect.type == EffectType::color_simplify && effect.color_simplify.temporal_stability>0) ||
      (effect.type == EffectType::ink_lines && effect.ink_lines.temporal_stability>0) ||
      (effect.type == EffectType::auto_gain && effect.auto_gain.use_reference_frame) ||
      effect.type == EffectType::video_denoise || effect.type == EffectType::deflicker ||
      (effect.type == EffectType::nan_cleanup && effect.nan_cleanup.method == NanCleanupMethod::frames) ||
      (effect.type == EffectType::temporal_shift && !effect.temporal_shift.freeze));
}

// `input_moves`: whether anything an input-history effect reads can differ between
// frames (playback_input_moves). Without it those effects are not clocks.
inline bool time_driven_style(const StyleDefinitionIntent& style, bool input_moves = true) {
  return std::ranges::any_of(style.effects, [&](const auto& effect) {
    if (input_moves && input_history_effect(effect)) return true;
    return effect.enabled && (
        effect.type == EffectType::datamosh || effect.type == EffectType::organic_flow || effect.type == EffectType::ink_bleed ||
        (effect.type == EffectType::dither && evolving_dither(effect.dither)) ||
        (effect.type == EffectType::display && display_uses_time(effect.display, !effect.fields.empty())) ||
        (effect.type == EffectType::rain_drops) ||
        (effect.type == EffectType::halftone && halftone_fx_time_driven(effect.halftone, !effect.fields.empty())) ||
        (effect.type == EffectType::speed_lines && speed_lines_time_driven(effect.speed_lines)) ||
        (effect.type == EffectType::lens_flare && lens_flare_time_driven(effect.lens_flare)));
  });
}

inline bool time_driven_trim(const GenerateModifierIntent& value) {
  return value.kind == GenerateModifierKind::trim &&
      ((value.trim.units == TrimUnits::distance ? value.trim.distance_speed : value.trim.speed) != 0.0 ||
       std::ranges::any_of(value.field_assignments, [](const auto& layer) {
         return layer.enabled && layer.mode == FieldLayerMode::value &&
             field_assignment_affects(layer, "trim.speed");
       }));
}

// Glyph cycling replaces a share of a Halftone generator's marks over time.
inline bool time_driven_halftone(const GenerateModifierIntent& value) {
  return value.kind == GenerateModifierKind::halftone && halftone_uses_glyphs(value.halftone.shape) &&
      value.halftone.cycle > 0 && value.halftone.cycle_rate > 0;
}

inline bool time_driven_path(const PointGenerationIntent& value) {
  return value.cloner_distribution == ClonerDistribution::path &&
      (value.cloner_path_speed != 0.0 || value.cloner_path_speed_variation != 0.0);
}

// A Cloner whose Effector stack can delay or advance members in time.
inline bool cloner_time_offset_active(const Document& document, const GenerateModifierIntent& cloner) {
  if (!clones_child_sources(cloner.kind)) return false;
  return std::ranges::any_of(cloner.cloner_effectors, [&](const EffectorAssignment& assignment) {
    const auto* effector = document.find_effector(assignment.effector_id);
    if (!effector || effector->kind == EffectorKind::target || effector->kind == EffectorKind::delete_members) return false;
    return effector->channels.time_offset != 0.0 ||
        std::ranges::any_of(document.composed_read_animation_tracks(), [&](const auto& track) {
          return track.owner == effector->id && track.property == kEffectorTimeOffset && track.enabled && !track.keys.empty();
        }) ||
        // Mask layers scale the authored offset; only Value layers can set one over zero.
        std::ranges::any_of(effector->fields, [](const FieldAssignment& layer) {
          return layer.enabled && layer.mode == FieldLayerMode::value && field_assignment_affects(layer, "effector.time_offset");
        });
  });
}

// An Alembic proxy is sampled live every frame and has no tracks. It moves only
// when its bound archive node, or an ancestor in its chain, has several samples;
// a missing or disabled reference holds the saved pose.
inline bool alembic_proxy_animated(const Document& document, const AlembicProxy& proxy) {
  const auto* reference = document.find_group(proxy.reference);
  if (!reference || !reference->enabled || !reference->alembic || !reference->alembic->source) return false;
  const auto& nodes = reference->alembic->source->nodes;
  const auto found = std::ranges::find(nodes, proxy.path, &AlembicSourceNode::path);
  if (found == nodes.end()) return false;
  if (found->cameras.size() > 1) return true;
  for (auto index = std::optional{static_cast<std::size_t>(found - nodes.begin())};
       index && *index < nodes.size(); index = nodes[*index].parent)
    if (nodes[*index].transforms.size() > 1 || nodes[*index].visibility.size() > 1) return true;
  return false;
}

// Whether a frozen Temporal Shift on the clip's own Style replaces every pixel
// the clip shows with its Freeze At moment, so the clip never follows the clock.
// Conservative: anything else that reads the clip (an Instance, an FX stage
// capture, another object's FX or material source, a pixel-reading Field) sees
// it play, and partial FX opacity, masks or blending let the playing input through.
inline bool video_frozen_by_temporal_shift(const Document& document, const Uuid& id) {
  const auto& tracks = document.composed_read_animation_tracks();
  const auto keyed = [&](const Uuid& owner, std::string_view property) {
    return std::ranges::any_of(tracks, [&](const auto& track) {
      return track.enabled && !track.keys.empty() && track.owner == owner && track.property == property;
    });
  };
  if (std::ranges::any_of(document.instances(), [&](const auto& value) { return value.source == id; }) ||
      std::ranges::any_of(document.fx_branch_sources(), [&](const auto& value) { return value.owner == id; }))
    return false;
  if (std::ranges::any_of(document.fields(), [](const auto& field) {
        return field.kind == FieldKind::image || field.kind == FieldKind::color_range ||
            field.kind == FieldKind::optical_flow || field.kind == FieldKind::curvature ||
            field.kind == FieldKind::depth_ai;
      })) return false;
  const auto names = [&](const std::optional<Uuid>& value) { return value && *value == id; };
  for (const auto& style : document.appearance.style_definitions()) {
    for (const auto& entry : style.entries)
      if (names(entry.material.sdf_source) || names(entry.material.pattern_source) ||
          names(entry.material.curvature_source) || names(entry.material.thickness_source)) return false;
    for (const auto& effect : style.effects) {
      for (const auto* source : {&effect.path_blur_source, &effect.lens_source, &effect.keyer_clean_plate,
               &effect.keyer_solid_source, &effect.keyer_garbage_source, &effect.fx_reference_source,
               &effect.st_map_source, &effect.texture_source, &effect.focus_blur_source, &effect.surface_source,
               &effect.surface_reflection_source, &effect.light_wrap_source, &effect.tone_matte_source,
               &effect.refine_matte_keep, &effect.refine_matte_remove, &effect.lens_flare_dirt_image,
               &effect.vignette_source, &effect.transition_shape_source, &effect.slice_source,
               &effect.transition_luma_source, &effect.mask_source})
        if (names(*source)) return false;
      for (const auto& element : effect.lens_flare.elements)
        if (names(element.image)) return false;
    }
  }
  const auto* appearance = document.appearance.appearance_of(id);
  if (!appearance) return false;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* style = tag && tag->enabled ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!style) continue;
    for (const auto& effect : style->effects) {
      if (effect.type != EffectType::temporal_shift || !effect.enabled || !effect.temporal_shift.freeze ||
          effect.group || effect.opacity < 1 || effect.blend_mode != EffectBlendMode::normal) continue;
      const auto property = [&](std::string_view field) { return effect_animation_property(effect.id, field); };
      if (keyed(style->id, property("enabled")) || keyed(style->id, property("opacity")) ||
          keyed(style->id, property("blend_mode")) || keyed(style->id, property("temporal_shift.freeze"))) continue;
      if (std::ranges::any_of(effect.fields, [](const auto& layer) {
            return layer.enabled && field_assignment_affects(layer, "opacity");
          })) continue;
      if (std::ranges::any_of(style->effects, [&](const auto& mask) {
            return mask.enabled && mask.mask_target && *mask.mask_target == effect.id;
          })) continue;
      return true;
    }
  }
  return false;
}

namespace detail {
inline bool playback_clocks(const Document& document, const std::function<bool(const Uuid&)>& within,
    bool input_history);
} // namespace detail

// Whether anything an input-history effect (input_history_effect) reads can differ
// between frames: keys, Drawing Layer cels, or any other clock. Conservative: it
// does not trace which objects a particular Style reads.
inline bool playback_input_moves(const Document& document,
    const std::function<bool(const Uuid&)>& within = {}) {
  const auto in = [&](const Uuid& id) { return !within || within(id); };
  if (std::ranges::any_of(document.composed_read_animation_tracks(), [&](const auto& track) {
        return track.enabled && !track.keys.empty() && in(track.owner);
      })) return true;
  if (std::ranges::any_of(document.groups(), [&](const auto& group) {
        return group.drawing_sheet && in(group.id);
      })) return true;
  return detail::playback_clocks(document, within, false);
}

// `within` limits the question to the nodes it accepts (a source closure); empty: the
// whole document.
inline bool playback_has_time_dependencies(const Document& document,
    const std::function<bool(const Uuid&)>& within = {}) {
  return detail::playback_clocks(document, within, true);
}

// `input_history`: count input-history effects as clocks when their input moves.
inline bool detail::playback_clocks(const Document& document,
    const std::function<bool(const Uuid&)>& within, bool input_history) {
  const auto in = [&](const Uuid& id) { return !within || within(id); };
  std::optional<bool> moves;
  const auto input_moves = [&] {
    if (!moves) moves = input_history && playback_input_moves(document, within);
    return *moves;
  };
  const auto& tracks = document.composed_read_animation_tracks();
  const auto tracked = [&](const Uuid& owner, std::string_view prefix) {
    return std::ranges::any_of(tracks, [&](const auto& track) {
      return track.enabled && !track.keys.empty() && track.owner == owner && track.property.starts_with(prefix);
    });
  };
  const auto history = [&](const auto& layers) { return field_echo_history_frames(layers, tracks) != 0; };
  for (const auto& field : document.fields())
    if (in(field.id) && (field.kind == FieldKind::time || field.kind == FieldKind::growth || field.kind == FieldKind::sound || field.kind == FieldKind::point || field.kind == FieldKind::particle_property || tracked(field.id, kFieldKind) ||
        (field.kind == FieldKind::object && (object_field_motion(field.object.attribute) || tracked(field.id, kFieldObjectAttribute))))) return true;
  const auto path_clock = [&](const auto& value) {
    return time_driven_path(value) || tracked(value.id, "cloner.path.speed") ||
        tracked(value.id, "cloner.distribution");
  };
  for (const auto& value : document.point_generators()) if (in(value.id) && path_clock(value)) return true;
  // Editorial PCM follows a separate transport and never changes canvas pixels.
  const auto owned = [&](const auto& values) { return std::ranges::any_of(values, [&](const auto& value) { return in(value.owner); }); };
  const auto present = [&](const auto& values) { return std::ranges::any_of(values, [&](const auto& value) { return in(value.id); }); };
  if (owned(document.physics.rigid_bodies()) || owned(document.physics.ropes()) || owned(document.physics.fluids()) ||
      present(document.physics.physics_forces()) || present(document.physics.physics_constraints()) ||
      std::ranges::any_of(document.raster.images(), [&](const auto& image) {
        return in(image.id) && (image.gltf || (image.video && !is_editorial_audio(image) &&
            !video_frozen_by_temporal_shift(document, image.id))); })) return true;
  // Spring and Delay constraint tags keep moving after their drivers' last key.
  if (std::ranges::any_of(document.object_constraints.all(), [&](const auto& stack) {
        return in(stack.owner) && std::ranges::any_of(stack.tags, [](const auto& tag) { return constraint_kind_has_history(tag.kind); });
      })) return true;

  // Use the same noise traversal as evaluation. It includes materials, brushes,
  // deformers, Fields, Effectors and generators, including keyed speed drivers.
  // Merely adding another spatial object never requires a cache allowlist entry.
  const auto noise_offsets = noise_time_offsets(document, document.timeline().playback_start);
  if (std::ranges::any_of(noise_offsets, [&](const AnimationSample& sample) { return in(sample.owner); })) return true;

  if (document.has_node_graphs())
  for (const auto& owner : graph_objects(document)) if (in(owner)) for (const auto& graph : document.object_of(owner)->node_graphs)
    for (const auto& node : graph.nodes) {
      if (graph_node_uses_time(node)) return true;
      // Step keys can select a clock mode or enable noise evolution inside a held span.
      if (graph_node_family(node.kind) == PropertyGraphNodeKind::time_frame &&
          tracked(owner, graph_parameter_property(graph.id, node.id, "mode"))) return true;
      if (node.kind == PropertyGraphNodeKind::noise &&
          tracked(owner, graph_parameter_property(graph.id, node.id, "noise."))) return true;
    }

  // Material graphs (shader-graph.md) change per frame through Time nodes and Image Texture
  // frame ranges (texture_sequence.hpp), on every object whose Material tag reads them.
  const auto& materials = document.surface_materials.all();
  for (const auto& tag : materials.tags) {
    if (!tag.enabled || !in(tag.owner)) continue;
    const auto* graph = document.surface_materials.graph(tag.material);
    if (graph && material_graph_uses_time(*graph)) return true;
  }

  // FX Graph value nodes run for each object carrying their Style (fx_graph.hpp).
  bool fx_clock = false;
  visit_driven_fx_graphs(document, [&](const Uuid& owner, const StyleDefinitionIntent& definition, const EffectEntry& effect) {
    if (fx_clock || !in(owner)) return;
    for (const auto& node : effect.graph->nodes) {
      fx_clock = fx_clock || graph_node_uses_time(node) ||
          (graph_node_family(node.kind) == PropertyGraphNodeKind::time_frame &&
           tracked(definition.id, graph_parameter_property(effect.id, node.id, "mode"))) ||
          (node.kind == PropertyGraphNodeKind::noise &&
           tracked(definition.id, graph_parameter_property(effect.id, node.id, "noise.")));
    }
  });
  if (fx_clock) return true;

  // Node group definitions (including Node FX presets) hold their clocks internally.
  // A scoped question counts them only when a node inside the scope runs a graph.
  if (!within || std::ranges::any_of(graph_objects(document), in))
  for (const auto& definition : document.node_groups())
    if (std::ranges::any_of(definition.nodes, [](const auto& node) { return graph_node_uses_time(node); })) return true;

  for (const auto& group : document.groups())
    if (in(group.id) && (group.particles_3d || group.recording || group.composition || history(group.layout_fields) ||
        (group.alembic_proxy && alembic_proxy_animated(document, *group.alembic_proxy)))) return true;
  for (const auto& bend : document.bends())
    if (in(bend.id) && history(bend.field_assignments)) return true;
  for (const auto& primitive : document.primitives())
    if (in(primitive.id) && history(primitive.field_assignments)) return true;
  for (const auto& text : document.texts())
    if (in(text.id) && history(text.field_assignments)) return true;
  for (const auto& image : document.raster.images())
    if (in(image.id) && history(image.field_assignments)) return true;
  for (const auto& effector : document.effectors()) {
    if (!in(effector.id)) continue;
    if (history(effector.fields) || time_driven_effector(effector)) return true;
    if (effector.kind == EffectorKind::random && (tracked(effector.id, kEffectorSpeed) ||
        (effector.random_speed != 0.0 && tracked(effector.id, kNodeEnabled)))) return true;
    // A held key can enable a clock later in the timeline. Key interpolation
    // alone does not make the resulting procedural output a held value.
    if ((effector.kind == EffectorKind::sound || effector.kind == EffectorKind::text) &&
        tracked(effector.id, "")) return true;
  }
  const bool animated = std::ranges::any_of(tracks,
      [](const auto& track) { return track.enabled && !track.keys.empty(); });
  for (const auto& generate : document.generate_modifiers()) {
    if (!in(generate.id)) continue;
    if (generate.kind == GenerateModifierKind::automata ||
        (clones_child_sources(generate.kind) && (path_clock(generate) || cloner_time_offset_active(document, generate)))) return true;
    // Native particles emit, move and expire even without keys or a Rigid Body tag.
    if (generate.kind == GenerateModifierKind::trail || generate.kind == GenerateModifierKind::particle_system) return true;
    if (history(generate.field_assignments) || time_driven_trim(generate)) return true;
    // A held key can start glyph cycling later in the timeline.
    if (time_driven_halftone(generate) ||
        (generate.kind == GenerateModifierKind::halftone && tracked(generate.id, "halftone.cycle"))) return true;
    if (generate.kind == GenerateModifierKind::speed_lines && (speed_lines_time_driven(generate.speed_lines.lines) ||
        tracked(generate.id, "speed_lines.boil_hold") || tracked(generate.id, "speed_lines.travel"))) return true;
    if (generate.kind == GenerateModifierKind::trim &&
        (tracked(generate.id, "trim.speed") || tracked(generate.id, "trim.distance_speed") ||
         tracked(generate.id, "trim.units") ||
         std::ranges::any_of(generate.field_assignments, [](const auto& layer) {
           return layer.mode == FieldLayerMode::value && field_assignment_affects(layer, "trim.speed");
         }))) return true;
    // Stabilization samples neighboring frames, including across held spans.
    if (generate.kind == GenerateModifierKind::extend_curve && animated &&
        (generate.extend_stabilize || tracked(generate.id, "extend.stabilize"))) return true;
  }
  for (const auto& style : document.appearance.style_definitions()) if (in(style.id)) for (const auto& effect : style.effects) {
    // A held Mode key can start timeline evolution after the playback-range start.
    if (is_grid_simulation(effect.type) &&
        tracked(style.id, effect_animation_property(effect.id,
            effect.type == EffectType::lenia ? "lenia.mode" : "reaction_diffusion.mode"))) return true;
    // Input-history effects hold over an input that never changes (input_history_effect).
    if (effect.type == EffectType::edge_smoothing && input_moves() &&
        (edge_smoothing_parameter_applies(effect.edge_smoothing, "edge_smoothing.temporal_stability") ||
         tracked(style.id, effect_animation_property(effect.id, "edge_smoothing.mode"))) &&
        (effect.edge_smoothing.temporal_stability > 0 ||
         tracked(style.id, effect_animation_property(effect.id, "edge_smoothing.temporal_stability")))) return true;
    if (effect.type == EffectType::color_simplify && input_moves() &&
        (effect.color_simplify.temporal_stability > 0 ||
         tracked(style.id, effect_animation_property(effect.id, "color_simplify.temporal_stability")))) return true;
    if (effect.type == EffectType::ink_lines && input_moves() &&
        (effect.ink_lines.temporal_stability > 0 ||
         tracked(style.id, effect_animation_property(effect.id, "ink_lines.temporal_stability")))) return true;
    // Freeze holds Temporal Shift at Freeze At; a keyed Freeze can still turn the clock on.
    if (effect.type == EffectType::temporal_shift && input_moves() &&
        (!effect.temporal_shift.freeze ||
         tracked(style.id, effect_animation_property(effect.id, "temporal_shift.freeze")))) return true;
    if (effect.type == EffectType::nan_cleanup && input_moves() &&
        (effect.nan_cleanup.method == NanCleanupMethod::frames ||
         tracked(style.id, effect_animation_property(effect.id, "nan_cleanup.method")))) return true;
    // Echo and Motion Blur sample the input at other times as well.
    if ((effect.type == EffectType::echo || effect.type == EffectType::motion_blur ||
            effect.type == EffectType::video_denoise || effect.type == EffectType::deflicker) && input_moves())
      return true;
    if (history(effect.fields) || effect.type == EffectType::datamosh || effect.type == EffectType::organic_flow ||
        effect.type == EffectType::ink_bleed)
      return true;
    if (effect.type == EffectType::display && (display_uses_time(effect.display, !effect.fields.empty()) ||
        tracked(style.id, effect_animation_property(effect.id, "display.signal_rate")) ||
        tracked(style.id, effect_animation_property(effect.id, "display.band_speed")) ||
        tracked(style.id, effect_animation_property(effect.id, "display.band_strength")) ||
        tracked(style.id, effect_animation_property(effect.id, "display.flicker")) ||
        tracked(style.id, effect_animation_property(effect.id, "display.row_offset")) ||
        tracked(style.id, effect_animation_property(effect.id, "display.row_dropout")))) return true;
    if (effect.type == EffectType::rain_drops) return true;
    // A key can start cycling later: Shape, Cycle and Cycle Rate tracks keep the clock.
    if (effect.type == EffectType::halftone && (halftone_fx_time_driven(effect.halftone, !effect.fields.empty()) ||
        tracked(style.id, effect_animation_property(effect.id, "halftone.cycle")) ||
        tracked(style.id, effect_animation_property(effect.id, "halftone.cycle_rate")) ||
        tracked(style.id, effect_animation_property(effect.id, "halftone.shape")))) return true;
    if (effect.type == EffectType::speed_lines && (speed_lines_time_driven(effect.speed_lines) ||
        tracked(style.id, effect_animation_property(effect.id, "speed_lines.boil_hold")) ||
        tracked(style.id, effect_animation_property(effect.id, "speed_lines.travel")))) return true;
    // Flicker, Shimmer, Sparkle/Shimmer Speed and Fog are clocks; a key can start one later.
    if (effect.type == EffectType::lens_flare) {
      if (lens_flare_time_driven(effect.lens_flare) ||
          tracked(style.id, effect_animation_property(effect.id, "lens_flare.flicker")) ||
          tracked(style.id, effect_animation_property(effect.id, "lens_flare.fog_evolution"))) return true;
      for (const auto& element : effect.lens_flare.elements)
        for (const auto* field : {"shimmer", "speed", "fog", "fog_drift", "drift"})
          if (tracked(style.id, effect_animation_property(effect.id, lens_flare_element_field(element.id, field))))
            return true;
    }
    if (effect.type == EffectType::dither &&
        (evolving_dither(effect.dither) || tracked(style.id, effect_animation_property(effect.id, "dither.method")) ||
         tracked(style.id, effect_animation_property(effect.id, "dither.animation")))) return true;
  }
  return false;
}
} // namespace vecto::core
