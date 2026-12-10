#include "vecto/core/fx_branch_source.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/reference_animation.hpp"
#include <algorithm>
#include <unordered_set>

namespace vecto::core {
const std::vector<FxBranchSource>& Document::fx_branch_sources() const noexcept { return fx_branch_sources_; }
const FxBranchSource* Document::find_fx_branch_source(const Uuid& id) const noexcept {
  const auto& sources = fx_branch_sources();
  const auto found = std::ranges::find(sources, id, &FxBranchSource::id);
  return found == sources.end() ? nullptr : &*found;
}
bool valid_fx_branch_source(const Document& document, const FxBranchSource& source) noexcept {
  if (!document.object_of(source.owner)) return false;
  const auto owners = document.appearance.style_owners(source.definition);
  if (std::ranges::find(owners, source.owner) == owners.end()) return false;
  const auto* effects = document.effects.effect_entries(source.definition);
  if (!effects) return false;
  const auto group = std::ranges::find(*effects, source.group, &EffectEntry::id);
  return group != effects->end() && group->type != EffectType::mask && group->type != EffectType::step && group->type != EffectType::unknown && !effect_inside_mask(*effects, group->group);
}
bool Document::register_fx_branch_source(const FxBranchSource& source) {
  if (!is_uuid_v7(source.id.text()) || contains_node(source.id) || !valid_fx_branch_source(*this, source)) return false;
  if (const auto* existing = find_fx_branch_source(source.id)) return *existing == source;
  fx_branch_sources_.push_back(source);
  return true;
}
std::string fx_branch_source_name(const Document& document, const FxBranchSource& source) {
  if (!valid_fx_branch_source(document, source)) return "Missing FX branch";
  const auto* effects = document.effects.effect_entries(source.definition);
  const auto group = std::ranges::find(*effects, source.group, &EffectEntry::id);
  if (group == effects->end()) return "Missing FX branch";
  const auto stack_name = [&](std::vector<EffectEntry>::const_iterator effect) {
    if (effect->type == EffectType::group) return effect->group_name;
    return std::string(effect_type_display_name(effect->type)) + " [" + std::to_string(std::distance(effects->begin(), effect) + 1) + "]";
  };
  // A node of an FX Graph is named inside its graph: list positions mean nothing there.
  if (group->group)
    if (const auto container = std::ranges::find(*effects, *group->group, &EffectEntry::id);
        container != effects->end() && container->type == EffectType::fx_graph)
      return std::string(document.name_of(source.owner)) + " / " + stack_name(container) + " \u203a " +
             std::string(effect_type_display_name(group->type));
  return std::string(document.name_of(source.owner)) + " / " + stack_name(group);
}

FxBranchCapturePlan fx_branch_capture_plan(const Document& document, const FxBranchSource& source, bool retained_keys) {
  FxBranchCapturePlan result;
  const auto* effects = document.effects.effect_entries(source.definition);
  if (!effects || !valid_fx_branch_source(document, source)) return result;
  std::unordered_set<Uuid> needed, inputs, outputs;
  const auto find = [&](const Uuid& id) -> const EffectEntry* {
    const auto it = std::ranges::find(*effects, id, &EffectEntry::id);
    return it == effects->end() ? nullptr : &*it;
  };
  const auto previous = [&](const EffectEntry& effect) {
    if (effect.group_input == EffectGroupInput::previous_result) return true;
    if (retained_keys)
      if (const auto* track = document.find_composed_read_animation_track(source.definition, effect_animation_property(effect.id, "group_input")))
        for (const auto& key : track->keys)
          if (const auto* value = std::get_if<std::string>(&key.value); value && *value == "previous_result") return true;
    return false;
  };
  // Stage dependencies are separate from owner-final dependencies. In particular,
  // a branch using Object Original does not read its owner's later effects.
  const auto require = [&](auto&& self, const EffectEntry& effect, bool output) -> void {
    needed.insert(effect.id);
    if (inputs.insert(effect.id).second) {
      bool original = effect.type == EffectType::group && effect.group_input == EffectGroupInput::object_original;
      if (original && retained_keys)
        if (const auto* track = document.find_composed_read_animation_track(source.definition, effect_animation_property(effect.id, "group_input")))
          for (const auto& key : track->keys)
            if (const auto* value = std::get_if<std::string>(&key.value); value && *value != "object_original") original = false;
      if (effect.group) if (const auto* parent = find(*effect.group)) {
        if (!original) self(self, *parent, false);
        else for (auto ancestor = parent; ancestor;) {
          needed.insert(ancestor->id);
          ancestor = ancestor->group ? find(*ancestor->group) : nullptr;
        }
      }
      // An FX Graph member reads its graph's wiring, not the members listed before it: the
      // whole graph is kept and the capture moves its Output (fx-graph.md section 13).
      const auto* container = effect.group ? find(*effect.group) : nullptr;
      if (container && container->type == EffectType::fx_graph) {
        for (const auto& member : *effects)
          if (member.group == container->id && member.type != EffectType::mask) self(self, member, true);
      } else if (effect.type != EffectType::group || previous(effect)) {
        for (const auto& earlier : *effects) {
          if (earlier.id == effect.id) break;
          if (earlier.group == effect.group && earlier.type != EffectType::mask) self(self, earlier, true);
        }
      }
    }
    const bool container = effect.type == EffectType::group || effect.type == EffectType::fx_graph;
    if (output && outputs.insert(effect.id).second && container)
      for (const auto& child : *effects) if (child.group == effect.id) self(self, child, true);
  };
  if (const auto* group = find(source.group)) require(require, *group, true);
  // A nested output in an accumulating loop also depends on the full previous
  // pass. Preserve Steps and every possible pass under retained iteration keys.
  for (auto group = find(source.group); group && group->group;) {
    group = find(*group->group);
    if (!group) break;
    bool repeats = group->repeat.iterations > 1;
    if (retained_keys)
      if (const auto* track = document.find_composed_read_animation_track(source.definition,effect_animation_property(group->id,"repeat.iterations")))
        for (const auto& key : track->keys)
          if (const auto* count = std::get_if<double>(&key.value); count && *count > 1) repeats = true;
    if (repeats) require(require,*group,true);
  }
  // Masks are bound to a stage by identity, rather than the mask's list position.
  for (const auto& effect : *effects)
    if (effect.type == EffectType::mask && (effect.mask_target && (outputs.contains(*effect.mask_target) || !find(*effect.mask_target)))) {
      needed.insert(effect.id);
      for (const auto& child : *effects) if (effect_descends_from(*effects, child.id, effect.id)) needed.insert(child.id);
    }
  const auto add = [&](const std::optional<Uuid>& id) {
    if (id && std::ranges::find(result.dependencies, *id) == result.dependencies.end()) result.dependencies.push_back(*id);
  };
  const auto references = [&](const Uuid& definition, const EffectEntry& effect) {
    const auto ref = [&](const std::optional<Uuid>& value, std::string_view field) {
      add(value);
      if (retained_keys) if (const auto* track = document.find_composed_read_animation_track(definition, effect_animation_property(effect.id, field)))
        for (const auto& key : track->keys)
          if (const auto* id = std::get_if<std::string>(&key.value); id && !id->empty()) add(Uuid{*id});
    };
    switch (effect.type) {
      case EffectType::delta_keyer:
        ref(effect.keyer_clean_plate,"delta_keyer.clean_plate"); ref(effect.keyer_solid_source,"delta_keyer.solid_source");
        ref(effect.keyer_garbage_source,"delta_keyer.garbage_source"); break;
      case EffectType::fx_reference: ref(effect.fx_reference_source,"fx_reference.source"); break;
      case EffectType::slope_blur:
      case EffectType::texture_blend:
        ref(effect.texture_source, texture_source_property(effect.type));
        break;
      case EffectType::st_map: ref(effect.st_map_source,"st_map.source_object"); break;
      case EffectType::surface_map:
        ref(effect.surface_source,"surface_map.source_object"); ref(effect.surface_reflection_source,"surface_map.reflection_object"); break;
      case EffectType::light_wrap: ref(effect.light_wrap_source,"light_wrap.source_object"); break;
      case EffectType::lens_flare: ref(effect.lens_flare_dirt_image,"lens_flare.dirt_image"); break;
      case EffectType::tone: ref(effect.tone_matte_source,"tone.matte_source"); break;
      case EffectType::refine_matte:
        ref(effect.refine_matte_keep,"refine_matte.keep_source"); ref(effect.refine_matte_remove,"refine_matte.remove_source"); break;
      case EffectType::lens_blur: ref(effect.lens_source,"lens.source"); break;
      case EffectType::focus_blur: ref(effect.lens_source,"focus_blur.aperture_source"); break;
      case EffectType::transition: ref(effect.transition_luma_source,"transition.luma_source"); break;
      case EffectType::mask: ref(effect.mask_source,"mask.source"); break;
      default: break;
    }
  };
  for (const auto& effect : *effects) if (needed.contains(effect.id)) {
    result.effects.push_back(effect.id);
    if (effect.type == EffectType::group && !inputs.contains(effect.id)) result.scaffold_groups.push_back(effect.id);
    else references(source.definition, effect);
  }
  // Earlier Style tags supply the selected Style's original input.
  if (const auto* appearance = document.appearance.appearance_of(source.owner))
    for (const auto& id : appearance->style_tags) {
      const auto* tag = document.appearance.find_style_tag(id);
      if (!tag) continue;
      if (tag->definition == source.definition) break;
      if (const auto* style = document.appearance.find_style_definition(tag->definition))
        for (const auto& effect : style->effects) references(style->id, effect);
    }
  result.mask_targets.assign(outputs.begin(), outputs.end());
  if (const auto* children = document.children_of(source.owner)) for (const auto& child : *children) {
    const auto* mask = document.masks.find(child);
    if (!mask || (mask->component && (outputs.contains(*mask->component) || !find(*mask->component)))) add(child);
  }
  if (const auto* instance = document.find_instance(source.owner)) add(instance->source);
  if (const auto* group = document.find_group(source.owner); group && group->composition) add(group->composition->source);
  const PointGenerationIntent* points = document.find_point_generator(source.owner);
  if (const auto* generator = document.find_generate_modifier(source.owner)) {
    points = generator;
    for (const auto& target : {generator->halftone.source, generator->halftone.custom_shape,
             generator->circle_packing.target, generator->maze.cutters, generator->maze.solution_source,
             generator->puzzle.outline_shape, generator->puzzle.cut_lines, generator->puzzle.tab_profile}) add(target);
    for (const auto& shape : generator->halftone.shapes) add(shape);
  }
  if (points) for (const auto& target : {points->cloner_area_reference, points->cloner_path_reference,
          points->cloner_point_cloud_reference}) add(target);
  for (const auto property : {kSplineReference, kSplineRailReference, kSliceExtendCutters, kFitCurveBoundary,
           kFieldPathReference, kFieldImageReference, kFieldPointReference})
    if (const auto* target = procedural_reference_target(document, source.owner, property)) add(*target);
  if (retained_keys) for (const auto& track : document.composed_read_animation_tracks())
    if (track.owner == source.owner && procedural_reference_property(track.property))
      for (const auto& key : track.keys)
        if (const auto* value = std::get_if<std::string>(&key.value); value && !value->empty()) add(Uuid{*value});
  return result;
}
bool remap_copied_fx_branch_sources(Document& destination, const Document& source,
    std::unordered_map<std::string,Uuid>& nodes,
    const std::unordered_map<std::string,std::unordered_map<std::string,Uuid>>& components) {
  for (const auto& branch : source.fx_branch_sources()) {
    const auto owner = nodes.find(branch.owner.text());
    if (owner == nodes.end()) continue;
    auto copy = branch; copy.id = make_uuid_v7(); copy.owner = owner->second;
    const auto mapped = components.find(copy.owner.text());
    if (mapped != components.end()) {
      if (const auto group = mapped->second.find(copy.group.text()); group != mapped->second.end()) copy.group = group->second;
    }
    // Transfers store renewed component identities in the shared copy map; the
    // per-owner entry can still exist but be empty.
    if (copy.group == branch.group)
      if (const auto group = nodes.find(copy.group.text()); group != nodes.end()) copy.group = group->second;
    for (const auto& definition : destination.appearance.style_definitions())
      if (std::ranges::find(definition.effects,copy.group,&EffectEntry::id) != definition.effects.end()) { copy.definition = definition.id; break; }
    if (!valid_fx_branch_source(source,branch)) continue; // Unused deleted outputs have no live dependency.
    if (!destination.register_fx_branch_source(copy)) return false;
    nodes.emplace(branch.id.text(),copy.id);
  }
  return true;
}
} // namespace vecto::core
