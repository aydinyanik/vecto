#pragma once
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/graph_effects.hpp"

namespace vecto::core {
inline constexpr std::string_view kPathBlurGuideField = "path_blur_source";

[[nodiscard]] inline bool reference_animation_type(AnimationValueType type) noexcept {
  return type == AnimationValueType::reference || type == AnimationValueType::optional_reference;
}

[[nodiscard]] inline std::string optional_reference_value(const std::optional<Uuid>& value) {
  return value ? value->text() : std::string{};
}

[[nodiscard]] inline bool procedural_geometry_reference(std::string_view property) noexcept {
  return property == kClonerAreaReference || property == kClonerPathReference ||
      property == kClonerPointCloudReference || property == "halftone.source" ||
      property == "halftone.custom_shape" || property == "circle_packing.target" ||
      property == "maze.cutters" || property == "maze.solution_source" || property == "fluid.source" || property == kFitCurveBoundary ||
      property == "puzzle.outline_shape" || property == "puzzle.cut_lines" || property == "puzzle.tab_profile";
}

[[nodiscard]] inline bool same_procedural_geometry_references(
    const PointGenerationIntent& a, const PointGenerationIntent& b) noexcept {
  return a.cloner_area_reference == b.cloner_area_reference &&
      a.cloner_path_reference == b.cloner_path_reference &&
      a.cloner_point_cloud_reference == b.cloner_point_cloud_reference;
}

[[nodiscard]] inline bool same_procedural_geometry_references(
    const GenerateModifierIntent& a, const GenerateModifierIntent& b) noexcept {
  return same_procedural_geometry_references(static_cast<const PointGenerationIntent&>(a), b) &&
      a.halftone.source == b.halftone.source && a.halftone.custom_shape == b.halftone.custom_shape &&
      a.halftone.shapes == b.halftone.shapes &&
      a.circle_packing.target == b.circle_packing.target && a.maze.cutters == b.maze.cutters &&
      a.maze.solution_source == b.maze.solution_source && a.particles.emitters == b.particles.emitters &&
      a.puzzle.outline_shape == b.puzzle.outline_shape && a.puzzle.cut_lines == b.puzzle.cut_lines &&
      a.puzzle.tab_profile == b.puzzle.tab_profile &&
      a.particles.prototypes == b.particles.prototypes && std::ranges::equal(a.particles.prototype_bindings,
          b.particles.prototype_bindings, [](const auto& x, const auto& y) {
            return x.prototype == y.prototype && x.collision_proxy == y.collision_proxy;
          });
}

[[nodiscard]] inline bool procedural_reference_property(std::string_view property) noexcept {
  return procedural_geometry_reference(property) || property == kSplineReference ||
      property == kSliceExtendCutters || property == kFitCurveBoundary ||
      property == kSplineRailReference || property == kEffectorTarget ||
      property == kEffectorSpline || property == kFieldPathReference || property == kFieldImageReference || property == kFieldPointReference ||
      property == kMaskObjectSource;
}

template <class D> [[nodiscard]] match_const_t<D, std::optional<Uuid>>* procedural_reference_target_in(D& document, const Uuid& owner, std::string_view property) noexcept {
  if (auto* bend = find_in<BendIntent>(document, owner); bend && bend->kind == DeformerKind::fit_curve &&
      property == kFitCurveBoundary) return &bend->fit_curve.boundary;
  if (auto* bend = find_in<BendIntent>(document, owner); bend && bend->kind == DeformerKind::slice_extend &&
      property == kSliceExtendCutters) return &bend->slice_extend.cutters;
  if (auto* bend = find_in<BendIntent>(document, owner); bend && bend->kind == DeformerKind::spline) {
    if (property == kSplineReference) return &bend->spline;
    if (property == kSplineRailReference) return &bend->rail;
  }
  if (auto* effector = find_in<EffectorIntent>(document, owner)) {
    if (property == kEffectorTarget && effector->kind == EffectorKind::target) return &effector->target_node_id;
    if (property == kEffectorSpline && effector->kind == EffectorKind::spline) return &effector->spline_path_id;
  }
  if (auto* field = find_in<FieldIntent>(document, owner)) {
    if (property == kFieldPathReference) return &field->path_reference;
    if (property == kFieldPointReference) return &field->point_reference;
    if (property == kFieldImageReference) return &field->image_reference;
  }
  if (property == "fluid.source") if (auto* fluid = find_in<FluidIntent>(document, owner)) return &fluid->source;
  if (property == kMaskObjectSource) if (auto* mask = find_in<MaskObjectIntent>(document, owner)) return &mask->source;
  match_const_t<D, PointGenerationIntent>* points = find_in<PointGeneratorIntent>(document, owner);
  if (auto* generator = find_in<GenerateModifierIntent>(document, owner)) {
    if (generator->kind == GenerateModifierKind::maze && property == "maze.cutters") return &generator->maze.cutters;
    if (generator->kind == GenerateModifierKind::maze_solution && property == "maze.solution_source") return &generator->maze.solution_source;
    if (generator->kind == GenerateModifierKind::cloner) points = generator;
    if (generator->kind == GenerateModifierKind::halftone) {
      if (property == "halftone.source") return &generator->halftone.source;
      if (property == "halftone.custom_shape") return &generator->halftone.custom_shape;
    }
    if (generator->kind == GenerateModifierKind::circle_packing && property == "circle_packing.target")
      return &generator->circle_packing.target;
    if (generator->kind == GenerateModifierKind::puzzle) {
      if (property == "puzzle.outline_shape") return &generator->puzzle.outline_shape;
      if (property == "puzzle.cut_lines") return &generator->puzzle.cut_lines;
      if (property == "puzzle.tab_profile") return &generator->puzzle.tab_profile;
    }
  }
  if (points) {
    if (property == kClonerAreaReference) return &points->cloner_area_reference;
    if (property == kClonerPathReference) return &points->cloner_path_reference;
    if (property == kClonerPointCloudReference) return &points->cloner_point_cloud_reference;
  }
  return nullptr;
}
[[nodiscard]] inline const std::optional<Uuid>* procedural_reference_target(const Document& document, const Uuid& owner, std::string_view property) noexcept { return procedural_reference_target_in(document, owner, property); }

// How a procedural reference address validates its target.
enum class ProceduralReferenceRule : std::uint8_t {
  object, object_no_image, path, path_field, image_field, point_field, point_cloud,
  fluid_source, slice_cutters, fit_boundary, maze_solution, effector_target, mask_source
};

[[nodiscard]] inline bool is_curve_reference_source(const Document& document, const Uuid& source) noexcept {
  return document.find_path(source) || document.find_primitive(source) ||
      document.find_group(source) || document.find_bend(source) || document.find_generate_modifier(source) ||
      document.find_boolean(source) || document.find_blend(source) || document.find_instance(source) || document.find_text(source);
}

// A Path Field also takes a 3D Spline (docs/features/splines-3d.md section 8): 3D readers follow
// its points in 3D and planar readers its flattened curve. Other curve readers stay 2D-only.
[[nodiscard]] inline bool is_path_field_source(const Document& document, const Uuid& source) noexcept {
  return is_curve_reference_source(document, source) || document.splines_3d.find(source);
}

[[nodiscard]] inline ProceduralReferenceRule procedural_reference_rule(std::string_view property) noexcept {
  using enum ProceduralReferenceRule;
  if (property == kFieldPointReference) return point_field;
  if (property == "fluid.source") return fluid_source;
  if (property == kSliceExtendCutters) return slice_cutters;
  if (property == "maze.solution_source") return maze_solution;
  if (property == kFitCurveBoundary) return fit_boundary;
  if (property == kSplineReference || property == kSplineRailReference || property == kEffectorSpline) return path;
  if (property == kFieldImageReference) return image_field;
  if (property == kFieldPathReference) return path_field;
  if (property == kClonerPointCloudReference) return point_cloud;
  if (property == kEffectorTarget) return effector_target;
  if (property == kMaskObjectSource) return mask_source;
  if (property == "maze.cutters" || property == "halftone.custom_shape" || property == "circle_packing.target" ||
      property == "puzzle.outline_shape" || property == "puzzle.cut_lines" || property == "puzzle.tab_profile")
    return object_no_image;
  return object;
}

[[nodiscard]] inline bool valid_procedural_reference(const Document& document,
    const Uuid& owner, ProceduralReferenceRule rule, const AnimationValue& value) noexcept {
  const auto* id = std::get_if<std::string>(&value);
  if (!id) return false;
  if (id->empty()) return true;
  if (!is_uuid_v7(*id)) return false;
  const Uuid target{*id};
  switch (rule) {
    case ProceduralReferenceRule::point_field: {
      const auto* generator = document.find_generate_modifier(target);
      return target != owner && document.owning_artboard(target) == document.owning_artboard(owner) &&
          (document.point_source(target) || document.find_path(target) || document.find_primitive(target) || (generator && generator->kind == GenerateModifierKind::particle_system));
    }
    case ProceduralReferenceRule::fluid_source:
      return target != owner && document.point_source(target) &&
          document.owning_artboard(target) == document.owning_artboard(owner);
    case ProceduralReferenceRule::slice_cutters:
      return target != owner && (document.find_path(target) || document.find_primitive(target) || document.find_group(target) || document.find_bend(target) ||
          document.find_generate_modifier(target) || document.find_boolean(target));
    case ProceduralReferenceRule::fit_boundary:
      return valid_procedural_reference(document,owner,ProceduralReferenceRule::slice_cutters,value) &&
          document.owning_artboard(target)==document.owning_artboard(owner);
    case ProceduralReferenceRule::maze_solution: {
      const auto* maze = document.find_generate_modifier(target);
      return maze && maze->kind == GenerateModifierKind::maze;
    }
    case ProceduralReferenceRule::path:
      return target != owner && is_curve_reference_source(document, target);
    case ProceduralReferenceRule::image_field: return is_image_field_source(document, target);
    case ProceduralReferenceRule::path_field:
      return target != owner && is_path_field_source(document, target);
    case ProceduralReferenceRule::point_cloud: return document.point_source(target) != nullptr;
    case ProceduralReferenceRule::effector_target: return document.contains_node(target);
    // Any renderable object or spatial Field; never an Effector, another Mask or itself.
    case ProceduralReferenceRule::mask_source:
      if (document.find_fx_branch_source(target)) return true;
      return target != owner && document.object_of(target) && !document.find_effector(target) &&
          !document.masks.find(target);
    case ProceduralReferenceRule::object_no_image:
      if (document.raster.find_image(target)) return false;
      break;
    case ProceduralReferenceRule::object: break;
  }
  return document.object_of(target) && !document.point_source(target) &&
      !document.find_effector(target) && !document.find_field(target);
}

[[nodiscard]] inline bool valid_procedural_reference(const Document& document,
    const Uuid& owner, std::string_view property, const AnimationValue& value) noexcept {
  return procedural_reference_target(document, owner, property) &&
      valid_procedural_reference(document, owner, procedural_reference_rule(property), value);
}

[[nodiscard]] inline const EffectEntry* path_blur_reference_target(
    const Document& document, const Uuid& owner, std::string_view property) noexcept {
  // A Style definition's FX or an FX node of an object's graph (graph_effects.hpp).
  constexpr std::size_t kId = 36;
  if (!property.starts_with("effect.") || property.size() < 7 + kId) return nullptr;
  const auto tail = property.substr(7);
  const std::string member(tail.substr(0, kId));
  if (!is_uuid_v7(member)) return nullptr;
  const auto* effects = effect_list_of(document, owner, Uuid{member});
  if (!effects) return nullptr;
  for (const auto& effect : *effects) {
    if (effect.type == EffectType::path_blur && tail.starts_with(effect.id.text()) &&
        tail.substr(effect.id.text().size()) == ".path_blur_source") return &effect;
  }
  return nullptr;
}

[[nodiscard]] inline bool valid_path_blur_reference(
    const Document& document, const AnimationValue& value) noexcept {
  const auto* id = std::get_if<std::string>(&value);
  if (!id) return false;
  if (id->empty()) return true;
  if (!is_uuid_v7(*id)) return false;
  const Uuid target{*id};
  return is_curve_reference_source(document, target);
}

template <class D> [[nodiscard]] match_const_t<D, std::optional<Uuid>>* effect_source_reference_target_in(D& document, const Uuid& owner, std::string_view property) noexcept {
  // A Style definition's FX or an FX node of an object's graph (graph_effects.hpp).
  constexpr std::size_t kId = 36;
  if (!property.starts_with("effect.") || property.size() < 7 + kId) return nullptr;
  const auto tail = property.substr(7);
  const std::string member(tail.substr(0, kId));
  if (!is_uuid_v7(member)) return nullptr;
  auto* effects = effect_list_in(document, owner, Uuid{member});
  if (!effects) return nullptr;
  for (auto& effect : *effects) {
    if (effect.type == EffectType::lens_blur && tail == effect.id.text() + ".lens.source") return &effect.lens_source;
    if (effect.type==EffectType::delta_keyer) {
      if (tail==effect.id.text()+".delta_keyer.clean_plate") return &effect.keyer_clean_plate;
      if (tail==effect.id.text()+".delta_keyer.solid_source") return &effect.keyer_solid_source;
      if (tail==effect.id.text()+".delta_keyer.garbage_source") return &effect.keyer_garbage_source;
    }
    if (effect.type == EffectType::fx_reference && tail == effect.id.text() + ".fx_reference.source") return &effect.fx_reference_source;
    if (effect.type == EffectType::object_image && tail == effect.id.text() + ".object_image.source") return &effect.object_image_source;
    if (uses_texture_source(effect.type) &&
        tail == effect.id.text() + "." + std::string(texture_source_property(effect.type))) return &effect.texture_source;
    if (effect.type == EffectType::st_map && tail == effect.id.text() + ".st_map.source_object") return &effect.st_map_source;
    if (effect.type == EffectType::focus_blur && tail == effect.id.text() + ".focus_blur.depth_source") return &effect.focus_blur_source;
    if (effect.type == EffectType::focus_blur && tail == effect.id.text() + ".focus_blur.aperture_source") return &effect.lens_source;
    if (effect.type == EffectType::surface_map) {
      if (tail == effect.id.text() + ".surface_map.source_object") return &effect.surface_source;
      if (tail == effect.id.text() + ".surface_map.reflection_object") return &effect.surface_reflection_source;
    }
    if (effect.type == EffectType::light_wrap) {
      if (tail == effect.id.text() + ".light_wrap.source_object") return &effect.light_wrap_source;
      if (tail == effect.id.text() + ".light_wrap.point_object") return &effect.light_wrap_point;
    }
    if (effect.type == EffectType::tone) {
      if (tail == effect.id.text() + ".tone.matte_source") return &effect.tone_matte_source;
      if (tail == effect.id.text() + ".tone.light_point") return &effect.tone_light_point;
    }
    if (effect.type == EffectType::refine_matte) {
      if (tail == effect.id.text() + ".refine_matte.keep_source") return &effect.refine_matte_keep;
      if (tail == effect.id.text() + ".refine_matte.remove_source") return &effect.refine_matte_remove;
    }
    if (effect.type == EffectType::vignette && tail == effect.id.text() + ".vignette.source_object") return &effect.vignette_source;
    if (effect.type == EffectType::speed_lines) {
      if (tail == effect.id.text() + ".speed_lines.center_object") return &effect.speed_lines_center;
      if (tail == effect.id.text() + ".speed_lines.path_object") return &effect.speed_lines_path;
    }
    if (effect.type == EffectType::lens_flare && tail == effect.id.text() + ".lens_flare.light_object")
      return &effect.lens_flare_light;
    if (effect.type == EffectType::lens_flare && tail == effect.id.text() + ".lens_flare.dirt_image")
      return &effect.lens_flare_dirt_image;
    if (effect.type == EffectType::lens_flare && tail.starts_with(effect.id.text() + ".")) {
      const auto field = tail.substr(effect.id.text().size() + 1);
      if (const auto slot = parse_lens_flare_occluder_field(field))
        for (auto& occluder : effect.lens_flare_occluders)
          if (occluder.id == *slot) return &occluder.object;
      // A Textured element's image (LF-5): "lens_flare.element.<id>.image".
      if (const auto address = parse_lens_flare_element_field(field);
          address && address->field == "image" && !address->stop && !address->point)
        for (auto& element : effect.lens_flare.elements)
          if (element.id == address->element) return &element.image;
    }
    if (effect.type == EffectType::slice && tail == effect.id.text() + ".slice.source") return &effect.slice_source;
    if (effect.type == EffectType::coordinate_space && tail == effect.id.text() + ".coordinate_space.source") return &effect.coordinate_space_source;
    if (effect.type == EffectType::mask && tail == effect.id.text() + ".mask.source") return &effect.mask_source;
    if (effect.type != EffectType::transition || !tail.starts_with(effect.id.text())) continue;
    const auto field = tail.substr(effect.id.text().size());
    if (field == ".transition.shape_source") return &effect.transition_shape_source;
    if (field == ".transition.luma_source") return &effect.transition_luma_source;
  }
  return nullptr;
}
[[nodiscard]] inline const std::optional<Uuid>* effect_source_reference_target(const Document& document, const Uuid& owner, std::string_view property) noexcept { return effect_source_reference_target_in(document, owner, property); }
// How an effect source address validates its target.
// Position reads only a node's world origin, so Fields and other non-rendering nodes qualify.
// Data reads an Image object's samples as raw data (a depth pass) or a Depth (AI) Field; FX branch outputs have none.
// Pattern accepts only Pattern objects, whose evaluated tile is repeated.
// Drawn reads any drawn document object, never an FX branch output.
enum class EffectSourceRule : std::uint8_t { shape, object, mask, image, position, branch, data, pattern, drawn };

[[nodiscard]] inline EffectSourceRule effect_source_rule(std::string_view property) noexcept {
  if (property.ends_with("fx_reference.source")) return EffectSourceRule::branch;
  if (property.ends_with("object_image.source")) return EffectSourceRule::drawn;
  if (property.ends_with("focus_blur.depth_source")) return EffectSourceRule::data;
  if (property.ends_with(kStrokeFxPatternProperty)) return EffectSourceRule::pattern;
  if (property.ends_with("delta_keyer.clean_plate") || property.ends_with("delta_keyer.solid_source") ||
      property.ends_with("delta_keyer.garbage_source")) return EffectSourceRule::object;
  if (property.ends_with("transition.shape_source") || property.ends_with("slice.source") || property.ends_with("coordinate_space.source") ||
      property.ends_with("speed_lines.path_object") || property.ends_with("vignette.source_object")) return EffectSourceRule::shape;
  if (property.ends_with("slope_blur.source") || property.ends_with("texture_blend.source")) return EffectSourceRule::object;
  if (property.ends_with("st_map.source_object") || property.ends_with("lens.source") ||
      property.ends_with("focus_blur.aperture_source") ||
      property.ends_with("surface_map.source_object") ||
      property.ends_with("surface_map.reflection_object") || property.ends_with("light_wrap.source_object") ||
      property.ends_with("lens_flare.dirt_image")) return EffectSourceRule::object;
  if (property.ends_with("light_wrap.point_object") || property.ends_with("tone.light_point") ||
      property.ends_with("speed_lines.center_object") || property.ends_with("lens_flare.light_object"))
    return EffectSourceRule::position;
  if (property.ends_with("tone.matte_source") || property.ends_with("refine_matte.keep_source") ||
      property.ends_with("refine_matte.remove_source")) return EffectSourceRule::mask;
  if (property.ends_with("mask.source")) return EffectSourceRule::mask;
  if (property.find(kLensFlareOccluderPrefix) != std::string_view::npos) return EffectSourceRule::mask;
  return EffectSourceRule::image;
}

[[nodiscard]] inline bool valid_effect_source_reference(const Document& document,
    EffectSourceRule rule, const AnimationValue& value) noexcept {
  if (rule == EffectSourceRule::shape) return valid_path_blur_reference(document, value);
  const auto* id = std::get_if<std::string>(&value);
  if (rule == EffectSourceRule::pattern) {
    if (!id || id->empty()) return id != nullptr;
    const auto* group = is_uuid_v7(*id) ? document.find_group(Uuid{*id}) : nullptr;
    return group && group->pattern.has_value();
  }
  if (rule == EffectSourceRule::drawn)
    return id && (id->empty() || (is_uuid_v7(*id) && document.object_of(Uuid{*id}) && !document.find_effector(Uuid{*id}) &&
        !document.find_field(Uuid{*id}) && !document.point_source(Uuid{*id})));
  if (id && rule != EffectSourceRule::position && rule != EffectSourceRule::data)
    if (document.find_fx_branch_source(Uuid{*id}))
      return true;
  if (rule == EffectSourceRule::branch) return id && id->empty();
  if (rule == EffectSourceRule::object)
    return id && (id->empty() || (is_uuid_v7(*id) && document.object_of(Uuid{*id}) &&
        !document.find_effector(Uuid{*id}) && !document.find_field(Uuid{*id}) && !document.point_source(Uuid{*id})));
  if (rule == EffectSourceRule::mask)
    return id && (id->empty() || (is_uuid_v7(*id) && document.object_of(Uuid{*id}) && !document.find_effector(Uuid{*id})));
  if (rule == EffectSourceRule::position)
    return id && (id->empty() || (is_uuid_v7(*id) && document.world_matrix(Uuid{*id}).has_value()));
  if (rule == EffectSourceRule::data && id && is_uuid_v7(*id))
    if (const auto* field = document.find_field(Uuid{*id}); field && field->kind == FieldKind::depth_ai) return true;
  return id && (id->empty() || (is_uuid_v7(*id) && document.raster.find_image(Uuid{*id})));
}

[[nodiscard]] inline bool valid_effect_source_reference(const Document& document,
    std::string_view property, const AnimationValue& value) noexcept {
  return valid_effect_source_reference(document, effect_source_rule(property), value);
}

// A Lens Flare occluder: any drawn object the shared mask-source rule accepts. Fields
// occlude as the FX's Field layers instead.
[[nodiscard]] inline bool valid_lens_flare_occluder_object(const Document& document, const Uuid& object) noexcept {
  return !object.text().empty() && !document.find_field(object) &&
      valid_effect_source_reference(document, EffectSourceRule::mask, AnimationValue{std::string(object.text())});
}

template <class D> [[nodiscard]] match_const_t<D, std::optional<Uuid>>* sdf_reference_target_in(D& document, const Uuid& owner, std::string_view property) noexcept {
  auto* material = material_animation_target_in(document, owner, property);
  // Keep the source addressable while a material-type track makes it dormant.
  if (!material || material->type == FillMaterialType::unknown) return nullptr;
  if (property == "sdf_source") return &material->sdf_source;
  if (property == "curvature.source") return &material->curvature_source;
  if (property == "thickness.source") return &material->thickness_source;
  return nullptr;
}
[[nodiscard]] inline const std::optional<Uuid>* sdf_reference_target(const Document& document, const Uuid& owner, std::string_view property) noexcept { return sdf_reference_target_in(document, owner, property); }
[[nodiscard]] inline std::optional<Uuid>* mutable_sdf_reference_target(Document& document, const Uuid& owner, std::string_view property) noexcept { return sdf_reference_target_in(document, owner, property); }

[[nodiscard]] inline bool valid_sdf_reference(
    const Document& document, const AnimationValue& value) noexcept {
  const auto* id = std::get_if<std::string>(&value);
  if (!id) return false;
  if (id->empty()) return true;
  if (!is_uuid_v7(*id)) return false;
  const Uuid target{*id};
  // SDF reads evaluated silhouettes, never another material's shaded output.
  return document.object_of(target) && !document.point_source(target) &&
      !document.find_effector(target) && !document.find_field(target);
}
}  // namespace vecto::core
