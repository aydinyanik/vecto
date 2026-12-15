#include "vecto/core/group_intent.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/character_draw_order.hpp"  // GAME-035
#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_property_eligibility.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "generate_property_eligibility.hpp"
#include "deformer_property_eligibility.hpp"
#include "effector_property_eligibility.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/procedural_animation.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

bool transform_property(std::string_view id) noexcept {
  return id == kTransformPositionX || id == kTransformPositionY ||
         id == kTransformRotation || id == kTransformScaleX ||
         id == kTransformScaleY || id == kTransformOriginX ||
         id == kTransformOriginY;
}

} // namespace

std::vector<Uuid>
EditorCore::eligible_targets(std::string_view property,
                         const std::vector<Uuid> &targets, const Document* frame_document) const {
  // Read only where a property needs it: the evaluated document waits for a busy evaluation.
  const auto evaluated = [&]() -> const Document& {
    return frame_document ? *frame_document : session.evaluated_document();
  };
  const auto effector_property = [&](const EffectorIntent &value) {
    return effector_property_eligible(value, property);
  };
  const auto field_property = [&](const FieldIntent &value) {
    const auto* shown = evaluated().find_field(value.id);
    // Index settings follow the evaluated Field alone.
    if (property == kFieldIndexSingleFull || property == kFieldIndexModulo || property == kFieldIndexPopulation) {
      return shown && shown->kind == FieldKind::index;
    }
    return field_property_eligible(shown ? shown->kind : value.kind, property);
  };
  const bool perspective_object_property = property.starts_with("perspective.") && (perspective_number(property) ||
      property == "perspective.mode" || property == "perspective.orientation" ||
      property == "perspective.facing");
  std::vector<Uuid> result;
  for (const auto &target : targets) {
    if (const auto* group = session_.document.find_group(target); group && group->alembic_proxy) continue;
    if (!gltf_proxy_property(session_.document,target,property))continue;
    if (property == kNodeGuide) {  // GAME-034: the Guide role, on every object; static
      if (session_.document.object_of(target)) result.push_back(target);
      continue;
    }
    if (property == kParticle3DChangeTarget || property == kParticle3DEventSource || property == kParticle3DSpawnCondition ||
        property == kParticle3DEmitterSource) {
      // Structural, not animated (particles-3d.md 4.2, 4.3).
      const auto role = property == kParticle3DChangeTarget ? Particle3DRole::change_group : Particle3DRole::emitter;
      if (const auto* group = session_.document.find_group(target);
          group && group->particles_3d && group->particles_3d->role == role) result.push_back(target);
      continue;
    }
    if (const auto* list = particle_3d_object_list(property)) {
      // Avoid's Objects and Follow Surface's Surfaces: structural, not animated (particles-3d.md 7.4).
      if (const auto* group = session_.document.find_group(target);
          group && group->particles_3d && group->particles_3d->role == list->role) result.push_back(target);
      continue;
    }
    if (property.starts_with("surface_material.")) {
      if(session_.document.surface_materials.find(target))result.push_back(target);
      continue;
    }
    if (property.starts_with("surface_material_tag.") || property.starts_with("particles3d.")) {
      if (animatable_property_type(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (property.starts_with("selection.")) {
      if (selection_object(session_.document, target)) result.push_back(target);
      continue;
    }
    if (property == kNodeDrawOrder) {  // GAME-035: parts inside a defined character only
      if (draw_order_character(session_.document, target)) result.push_back(target);
      continue;
    }
    if (selection_object(session_.document, target) &&
        (transform_property(property) || property.starts_with("transform.") || spatial_property(property) ||
         property.starts_with("appearance.") || property == kNodeOpacity || property == kNodeBlendMode ||
         property == kNodeIgnoreClip || property == kNodeClipChildren || property == kBaseFillColor ||
         property == kBaseStrokeColor || property == kBaseStrokeWidth || property == kBaseStrokeCap)) continue;
    if (property.starts_with("composition.")) {
      const auto* group = session_.document.find_group(target);
      if (group && group->composition && animatable_property_type(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (property.starts_with("dimension.")) {
      if (dimension_of(session_.document, target) && animatable_property_type(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (null_display_property(property)) {
      if (null_display_of(session_.document, target)) result.push_back(target);
      continue;
    }
    if (property == kGroupBlendMath) {  // Containers that composite their children (PASS-001).
      if (animatable_property_type(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (property == kDrawingShow || property == kGameCharacterActiveSkin ||  // GAME-032: Active Skin
        property.starts_with(kScanPropertyPrefix) ||
        property.starts_with(kPathPointAnimationPrefix)) {  // Show Drawing, Paper Cleanup, pose path points
      if (animatable_property_type(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (property.starts_with(kCustomPropertyPrefix)) {
      // Copies of an object keep their properties' ids, so they edit together.
      if (animatable_property_type(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (property == kLivePaintGap || property == kLivePaintExpand) {
      const auto* group = session_.document.find_group(target);
      if (group && group->live_paint) result.push_back(target);
      continue;
    }
    if (property.starts_with("pattern.")) {
      const auto* group = session_.document.find_group(target);
      if (group && group->pattern && pattern_base(*group->pattern, property)) result.push_back(target);
      continue;
    }
    if (perspective_object_property) {
      const auto owner = perspective_property_owner(session_.document, target, property);
      const auto* group = session_.document.find_group(owner);
      if (group && group->perspective && perspective_base(*group->perspective, property) &&
          !session_.document.effective_lock(target, LockScope::transform) &&
          std::ranges::find(result, owner) == result.end()) result.push_back(owner);
      continue;
    }
    if (property == "clip.gain" || property == "clip.mute") {
      const auto* image = session_.document.raster.find_image(target);
      if (image && has_audio_stream(*image) && image->video->editorial) result.push_back(target);
      continue;
    }
    if (is_video_retime_property(property)) {
      const auto* image = session_.document.raster.find_image(target);
      if (image && image->video && (!is_editorial_audio(*image) || property == "retime.mode" ||
          property == "retime.speed" || property == "retime.source_time")) result.push_back(target);
      continue;
    }
    if (property.starts_with("video.")) {
      const auto* image = session_.document.raster.find_image(target);
      if (image && image->video && video_timing_parameter(*image->video, property)) result.push_back(target);
      continue;
    }
    if (is_layout_property(property)) {
      if (layout_animation_base(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (mask_object_property(property)) {
      // A linked Mask edits and keys its master's shared settings.
      if (const auto* mask = session_.document.masks.find(target))
        result.push_back(mask_shared_property(property) ? mask_settings_owner(session_.document, *mask).id : target);
      continue;
    }
    if (solid_property(property)) {
      const auto* primitive = session_.document.find_primitive(target);
      // A 3D primitive's look is its Material tag; it keeps only AO, shadow receiving and ray visibility.
      if (primitive && primitive->kind == PrimitiveKind::parametric_3d &&
          !property.starts_with("solid.ao.") && !property.starts_with(kSolidVisibilityPrefix) &&
          property != kSolidReceiveShadows) continue;
      if (session_.document.solids.solid(target)) result.push_back(target);
      continue;
    }
    if (property.starts_with(kParametric3DPrefix)) {
      const auto* primitive = session_.document.find_primitive(target);
      if (primitive && primitive->kind == PrimitiveKind::parametric_3d &&
          parametric_3d_uses(primitive->parametric_3d.kind, property))
        result.push_back(target);
      continue;
    }
    if (property.starts_with("gltf.")) {
      const auto* image=session_.document.raster.find_image(target);
      if (image && image->gltf) result.push_back(target);
      continue;
    }
    if (property.starts_with("splat.")) {
      const auto* image = session_.document.raster.find_image(target);
      if (image && image->splat) result.push_back(target);
      continue;
    }
    if (plane_property(property)) {
      if (session_.document.planes.plane(target)) result.push_back(target);
      continue;
    }
    if (area_light_property(property)) {
      if (session_.document.area_lights.area_light(target)) result.push_back(target);
      continue;
    }
    if (layer_3d_export_property(property)) {
      // Export settings belong to explicit layer owners, like their path tracer settings.
      if (session_.document.layers_3d.find(target)) result.push_back(target);
      continue;
    }
    if (layer_3d_property(property)) {
      // Only explicit layer owners expose path tracer settings.
      if (session_.document.layers_3d.find(target)) result.push_back(target);
      continue;
    }
    const bool transformable = session_.document.transform_of(target) != nullptr;
    if (spatial_property(property)) {
      if (camera_property_value(session_.document, target, property)) result.push_back(target);
      continue;
    }
    if (bone_property(property) || property == kBoneLength) {
      if (property == kBoneLength ? bone_of(session_.document, target) != nullptr
                                  : bone_property_value(session_.document, target, property).has_value()) result.push_back(target);
      continue;
    }
    if (camera_of(session_.document, target) && (property == kTransformScaleX || property == kTransformScaleY)) continue;
    if (const auto* image = session_.document.raster.find_image(target); image && is_editorial_audio(*image) &&
        (transform_property(property) || property.starts_with("appearance.") || property.starts_with("image.") ||
         property == kNodeOpacity || property == kNodeBlendMode || property == kNodeIgnoreClip || property == kNodeClipChildren)) continue;
    const auto *owner_appearance = session_.document.appearance.appearance_of(target);
    const auto has_base_entry = [&](AppearanceEntryKind kind) {
      return owner_appearance && std::ranges::any_of(
          owner_appearance->base_entries,
          [kind](const AppearanceEntry &entry) { return entry.kind == kind; });
    };
    const bool has_base_fill = has_base_entry(AppearanceEntryKind::fill);
    const bool has_base_stroke = has_base_entry(AppearanceEntryKind::stroke);
    if (property == kBaseFillColor || property == kBaseStrokeColor ||
        property == kBaseStrokeWidth || property == kBaseStrokeCap) {
      // Paint entries, not a shape's default paint role, own these properties.
      if (property == kBaseFillColor ? has_base_fill : has_base_stroke)
        result.push_back(target);
      continue;
    }
    const auto* filter_group = session_.document.find_group(target);
    const bool eligible =
        (session_.document.find_bend(target) &&
         deformer_property_eligible(*session_.document.find_bend(target), property)) ||
        (property == kRopeStretchiness && session_.document.physics.rope(target)) ||
        (property.starts_with("fluid.") && session_.document.physics.fluid(target)) ||
        ((property == kGeometryOutput || property.starts_with(kGeneratedOutputPrefix)) &&
         object_output_property_eligible(evaluated(), target, property)) ||
        (property.starts_with(kTransformPrefix) && transformable &&
         transform_prefix_target(*session_.document.transform_of(target), property)) ||
        (property.starts_with("filter_layer.") && filter_group && filter_group->filter_layer) ||
        (filter_group && filter_group->recording && (recording_parameter(*filter_group->recording, property) || recording_boolean(*filter_group->recording, property))) ||
         (property.starts_with("point_generator.") && session_.document.find_point_generator(target)) ||
         (property.starts_with("point_cloud.") && session_.document.find_point_cloud(target)) ||
        (session_.document.find_point_generator(target) && point_generation_property_eligible(*session_.document.find_point_generator(target),property)) ||
        (transform_property(property) && transformable) ||
        (property == kNodeVisibility &&
         session_.document.visibility_of(target).has_value()) ||
        (property == kNodeEnabled &&
         session_.document.enabled_of(target).has_value()) ||
        (property == kNodeClipChildren && session_.document.supports_child_clipping(target)) ||
        ((property == kNodeIgnoreClip || property == kNodeOpacity ||
          property == kNodeBlendMode) && session_.document.object_of(target)) ||
        ((text_typography_property(property) || property == kTextDrawOrder || property == kTextDrawOrderSeed ||
          property == kTextContent || property == kTextFieldDecimals || property == kTextFieldDecimalSign) &&
         session_.document.find_text(target)) ||
        (property == kImageFit && session_.document.raster.find_image(target) &&
         image_source_target(*session_.document.raster.find_image(target))) ||
        ((property == kTextPathReference || property == kTextPathContour ||
          property == kTextPathStart || property == kTextPathEnd ||
          property == kTextPathNormalOffset ||
          property == kTextPathFlipDirection || property == kTextPathDeform) &&
         session_.document.find_text(target) &&
         session_.document.find_text(target)->path_binding) ||
        ((property == kBooleanMode || property == kBooleanBaseFillEnabled ||
          property == kNodeEnabled) &&
         session_.document.find_boolean(target)) ||
         (property == kBooleanCompoundWindingRule &&
          session_.document.find_boolean(target) &&
          evaluated().find_boolean(target)->mode == BooleanMode::compound) ||
         ((property == kBooleanPunchDirection || property == kBooleanPunchUseMotion ||
           property == kBooleanPunchExit || property == kBooleanPunchOutput) &&
          session_.document.find_boolean(target) &&
          evaluated().find_boolean(target)->mode == BooleanMode::punch) ||
        ((property == kBlendColorSpace || property == kBlendLongestHueRoute ||
          property == kBlendShapeSpline || property == kBlendColorSpline ||
          property == kBlendSpacingMode || property == kBlendIntermediateCount ||
          property == kBlendDistance || property == kBlendAlign ||
          property == kBlendRangeStart || property == kBlendRangeEnd ||
          property == kBlendRangeOffset || property == kBlendRangeMapFull ||
          property == kBlendRangeWrap ||
          property == kBlendReverseSpine || property == kBlendReverseStacking ||
          property == kBlendCombineEffects || property == kBlendDrawOrder || property == kBlendDrawOrderSeed ||
          property == kBlendSpine ||
          property == kBlendReverseA ||
          property == kBlendReverseB || property == kNodeEnabled) &&
         session_.document.find_blend(target)) ||
         (session_.document.find_generate_modifier(target) &&
          (!property.starts_with("particle.") || particle_property_available(session_.document, *session_.document.find_generate_modifier(target), property)) &&
          generate_property_eligible(*evaluated().find_generate_modifier(target),
                                     property)) ||
        ((property == kNodeEnabled || property == kNodeVisibility ||
          (session_.document.find_effector(target) &&
           effector_property(*session_.document.find_effector(target)))) &&
         session_.document.find_effector(target)) ||
        ((property == kNodeEnabled || property == kNodeVisibility ||
          (session_.document.find_field(target) &&
           field_property(*session_.document.find_field(target)))) &&
         session_.document.find_field(target)) ||
        (property.starts_with("scalar_noise.") &&
         ((session_.document.find_effector(target) &&
           session_.document.find_effector(target)->kind == EffectorKind::shader) ||
           (session_.document.find_field(target) &&
            session_.document.find_field(target)->kind == FieldKind::noise) ||
           (session_.document.find_bend(target) &&
            session_.document.find_bend(target)->kind == DeformerKind::noise) ||
           (session_.document.find_generate_modifier(target) &&
            session_.document.find_generate_modifier(target)->kind == GenerateModifierKind::flow_trails))) ||
        (property == kNodeEnabled && session_.document.find_primitive(target)) ||
        (session_.document.find_primitive(target) && primitive_has_property(*session_.document.find_primitive(target), property));
    const auto *text_intent = session_.document.find_text(target);
    const bool frame_extent =
        (property == kTextFrameWidth || property == kTextFrameHeight) && text_intent &&
        text_intent->layout_mode == TextLayoutMode::area;
    if (eligible || frame_extent)
      result.push_back(target);
  }
  return result;
}

} // namespace vecto::core
