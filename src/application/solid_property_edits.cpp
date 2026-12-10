#include "solid_property_edits.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/unrendered_objects.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/solid_color.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/surface_material.hpp"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <optional>
#include <string>

namespace vecto::core {
namespace {

// The descriptor value of an edit; relative numbers start from `shown`.
std::optional<AnimationValue> edit_value(const PropertyEdit& edit, AnimationValueType type,
                                         const std::optional<AnimationValue>& shown) {
  switch (type) {
    case AnimationValueType::number: {
      const auto* number = std::get_if<double>(&edit.value);
      if (!number) return std::nullopt;
      if (edit.mode == PropertyEditMode::absolute) return *number;
      const auto* current = shown ? std::get_if<double>(&*shown) : nullptr;
      if (!current) return std::nullopt;
      return edit.mode == PropertyEditMode::add ? *current + *number : *current * *number;
    }
    case AnimationValueType::integer: {
      if (const auto* text=std::get_if<std::string>(&edit.value)) {
        if (const auto* definition=find_property_definition(edit.id))
          for (const auto& option:definition->options) if (option.value==*text) return option.index;
        if(edit.id=="gltf.scene" || edit.id=="gltf.clip" || edit.id=="gltf.imported_camera") {
          std::int64_t index{};const auto parsed=std::from_chars(text->data(),text->data()+text->size(),index);
          if(parsed.ec==std::errc{} && parsed.ptr==text->data()+text->size())return index;
        }
        return std::nullopt;
      }
      const auto* number=std::get_if<double>(&edit.value);
      if (!number || !std::isfinite(*number)) return std::nullopt;
      double result=*number;
      if (edit.mode!=PropertyEditMode::absolute) {
        const auto* current=shown?std::get_if<std::int64_t>(&*shown):nullptr;
        if (!current) return std::nullopt;
        result=edit.mode==PropertyEditMode::add?double(*current)+result:double(*current)*result;
      }
      if (!std::isfinite(result) || std::abs(result)>1000000) return std::nullopt;
      return std::int64_t(std::llround(result));
    }
    case AnimationValueType::boolean:
      if (const auto* value = std::get_if<bool>(&edit.value)) return *value;
      return std::nullopt;
    case AnimationValueType::text:
      if (const auto* value = std::get_if<std::string>(&edit.value)) return *value;
      return std::nullopt;
    case AnimationValueType::color:
      if (const auto* value = std::get_if<Color>(&edit.value)) return *value;
      return std::nullopt;
    case AnimationValueType::optional_reference:
      if (const auto* value = std::get_if<std::string>(&edit.value)) return *value;
      return std::nullopt;
    default: return std::nullopt;
  }
}

}  // namespace

bool solid_property_edits(const std::vector<PropertyEdit>& edits) noexcept {
  return !edits.empty() && std::ranges::all_of(edits, [](const PropertyEdit& edit) {
    if (edit.id.starts_with(kParametric3DPrefix)) return true;
    return edit.id.starts_with("surface_material.") || edit.id.starts_with("surface_material_tag.") || edit.id.starts_with("gltf.") || edit.id.starts_with("splat.") || solid_property(edit.id) || plane_property(edit.id) || area_light_property(edit.id) ||
           layer_3d_property(edit.id) || mask_object_property(edit.id) || null_display_property(edit.id) ||
           edit.id.starts_with("dimension.") || custom_property_id(edit.id).has_value() || edit.id == kDrawingShow ||
           edit.id == kGameCharacterActiveSkin ||  // GAME-032
           edit.id.starts_with(kScanPropertyPrefix) || edit.id.starts_with(kPathPointAnimationPrefix);
  });
}

ActionResult apply_solid_property_edits(EditorCore& editor, const std::vector<PropertyEdit>& edits,
                                        const std::vector<Uuid>& targets,
                                        const std::vector<std::vector<Uuid>>* per_edit_targets) {
  if (per_edit_targets && per_edit_targets->size() != edits.size())
    return {false, "Mismatched property edit targets"};
  auto& document = editor.session_.document;
  Document candidate = document;
  std::vector<Uuid> owners;
  for (std::size_t index = 0; index < edits.size(); ++index) {
    const auto& edit = edits[index];
    const auto binding = bind_authored_property(edit.id);
    if (!binding) return {false, "unknown property identifier: " + edit.id};
    const auto& requested = per_edit_targets ? (*per_edit_targets)[index] : targets;
    auto eligible = editor.eligible_targets(edit.id, requested);
    if (eligible.empty() && edit.id.starts_with("solid.material.") &&
        std::ranges::any_of(requested, [&](const Uuid& id) { return surface_material_object(document, id); }))
      return {false, "A 3D primitive gets its look from a Material tag; drop a Material on it to change " + edit.id};
    if (eligible.empty()) return {false, "Select an eligible owner to edit " + edit.id};
    // Linked Masks share their master: edit it once.
    for (std::size_t i = eligible.size(); i-- > 1;)
      if (std::find(eligible.begin(), eligible.begin() + std::ptrdiff_t(i), eligible[i]) != eligible.begin() + std::ptrdiff_t(i))
        eligible.erase(eligible.begin() + std::ptrdiff_t(i));
    for (const auto& owner : eligible) {
      // A Null's rig shape and custom properties are not placement: only a full lock holds them.
      const bool unplaced = null_display_property(edit.id) || custom_property_id(edit.id).has_value() || edit.id == kDrawingShow ||
                            edit.id == kGameCharacterActiveSkin ||  // GAME-032
                            edit.id.starts_with(kScanPropertyPrefix);
      if (candidate.effective_lock(owner, LockScope::full_branch) ||
          (!unplaced && candidate.effective_lock(owner, LockScope::transform)))
        return {false, unplaced ? "The object is locked" : "The 3D settings are locked"};
      const auto* track = candidate.find_container_animation_track(owner, edit.id);
      const bool keyed = animatable_property_type(candidate,owner,edit.id) && (track ? track->enabled : editor.timeline_.auto_key);
      // Relative edits and keys start from what the canvas shows.
      const auto shown = bound_value(binding, track ? editor.session.evaluated_document() : candidate, owner);
      auto value = edit_value(edit, binding.property->type, shown);
      if (!value || !binding.property->accepts(*value)) return {false, "Invalid value for " + edit.id};
      // Direct shape edits refuse invalid ranges; sampled animation may overshoot
      // its keys and is clamped by the shared sampler instead of dropping a frame.
      if (edit.id.starts_with(kParametric3DPrefix)) {
        const auto numeric = std::get_if<double>(&*value);
        const auto integral = std::get_if<std::int64_t>(&*value);
        const double number = numeric ? *numeric : integral ? double(*integral) : 0;
        if ((numeric || integral) && (number < binding.property->minimum || number > binding.property->maximum))
          return {false, "Value outside the range for " + edit.id};
      }
      if (!rendering_color_accepted(candidate, edit.id, *value))
        return {false, "The color lies outside the 3D rendering space"};
      if (const auto* number = std::get_if<double>(&*value))
        value = std::clamp(*number, binding.property->minimum, binding.property->maximum);
      if (keyed) {
        if (!animation_component_editable(candidate, {owner, edit.id})) return {false, "Animated property is locked"};
        const auto interpolation = binding.property->step ? AnimationInterpolation::step
                                                          : editor.timeline_.default_interpolation;
        if (!candidate.upsert_animation_key(owner, edit.id, editor.timeline_.current_frame, *value, interpolation))
          return {false, "3D key edit failed atomically"};
      } else if (!assign_bound(binding, candidate, owner, *value)) {
        return {false, "3D edit failed atomically: " + edit.id};
      }
      if (!rendering_colors_fit(candidate, owner, edit.id))
        return {false, "The color, or one of its keyed channels, would leave the 3D rendering space"};
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
    }
  }
  if (candidate == document) return {true, {}};
  // A Mask source or stage can close a dependency cycle.
  if (std::ranges::any_of(edits, [](const PropertyEdit& edit) {
        return edit.id == kMaskObjectSource || edit.id == kMaskObjectStage;
      }) && !candidate.finite())
    return {false, "The Mask source would depend on its own result"};
  // A Null's rig shape is a canvas overlay unless a graph (a Link Property) reads its controls.
  const bool rendered = std::ranges::any_of(owners, [&](const Uuid& owner) { return graph_reads_object(candidate, owner); }) ||
      !std::ranges::all_of(edits, [](const PropertyEdit& edit) { return null_display_property(edit.id); });
  publish_component_edit(document, std::move(candidate), owners, rendered);
  editor.evaluate();
  return {true, {}};
}

}  // namespace vecto::core
