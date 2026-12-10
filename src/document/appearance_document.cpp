#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/lens_flare_edit.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/brush_properties.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/stroke_dash_animation.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/object_capabilities.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <iterator>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

constexpr std::size_t append_index = static_cast<std::size_t>(-1);

bool drawable(const Document& document, const Uuid& owner) noexcept {
  const auto* generate = document.find_generate_modifier(owner);
  const auto* group = document.find_group(owner);
  return (group && group->filter_layer) || document.raster.find_image(owner) || document.raster.find_paint_layer(owner) || document.find_text(owner) ||
      document.find_boolean(owner) || document.find_primitive(owner) ||
      document.find_path(owner) || generate || document.physics.fluid(owner);
}

bool compatible_tag(const Document& document, const Uuid& tag, const Uuid& owner) {
  if (!audio_fx_definition(document, tag)) {
    if (drawable(document, owner)) return true;
    // An FX-only tag may go wherever Add FX can put FX, such as a plain Null that
    // filters its children as one composite. Paint entries need a drawable owner.
    const auto* style = document.appearance.find_style_tag(tag);
    const auto* definition = style ? document.appearance.find_style_definition(style->definition) : nullptr;
    return definition && definition->entries.empty() && !document.masks.find(owner) &&
        object_capabilities(document, owner).image_effects;
  }
  const auto* image = document.raster.find_image(owner);
  return image && has_audio_stream(*image);
}

AppearanceEntry from_fill(const FillIntent& fill, bool enabled) {
  AppearanceEntry result;
  result.id = fill.id;
  result.kind = AppearanceEntryKind::fill;
  result.enabled = enabled;
  result.color = fill.color;
  return result;
}

AppearanceEntry from_stroke(const StrokeIntent& stroke, bool enabled) {
  AppearanceEntry result;
  result.id = stroke.id;
  result.kind = AppearanceEntryKind::stroke;
  result.enabled = enabled;
  result.color = stroke.color;
  result.stroke_width = stroke.width;
  result.stroke_cap = stroke.cap;
  return result;
}

std::size_t insertion_index(std::size_t requested, std::size_t size) noexcept {
  return requested == append_index ? size : std::min(requested, size);
}

void append_unique(std::vector<Uuid>& values, const Uuid& value) {
  if (std::ranges::find(values, value) == values.end()) values.push_back(value);
}

void assign_independent_stop_ids(std::vector<GradientStop>& copied,
                                 const std::vector<GradientStop>* current) {
  for (std::size_t index = 0; index < copied.size(); ++index) {
    copied[index].id = current && index < current->size()
        ? (*current)[index].id : make_uuid_v7();
  }
}

template<class Point>
void assign_independent_profile_ids(
    std::vector<Point>& copied,
    const std::vector<Point>* current) {
  for (std::size_t index = 0; index < copied.size(); ++index)
    copied[index].id = current && index < current->size()
        ? (*current)[index].id : make_uuid_v7();
}

void assign_independent_width_ids(
    std::vector<StrokeWidthKnot>& copied,
    const std::vector<StrokeWidthKnot>* current) {
  for (std::size_t index = 0; index < copied.size(); ++index)
    copied[index].id = current && index < current->size()
        ? (*current)[index].id : make_uuid_v7();
}

AppearanceEntry independent_entry_copy(const AppearanceEntry& source,
                                       const AppearanceEntry* current) {
  AppearanceEntry copy = source;
  copy.id = current ? current->id : make_uuid_v7();
  // The part is the target slot's structure, not a copied setting.
  copy.part = current ? current->part : AppearancePart::all;
  assign_independent_stop_ids(copy.material.stops,
      current ? &current->material.stops : nullptr);
  assign_independent_profile_ids(copy.material.noise.remap,
      current ? &current->material.noise.remap : nullptr);
  assign_independent_profile_ids(copy.material.freeform_points,
      current ? &current->material.freeform_points : nullptr);
  assign_independent_profile_ids(copy.dash_pattern,current ? &current->dash_pattern : nullptr);
  assign_independent_width_ids(copy.stroke_width_profile,
      current ? &current->stroke_width_profile : nullptr);
  if (copy.path_length_material) {
    const auto* current_stops = current && current->path_length_material
        ? &current->path_length_material->stops : nullptr;
    assign_independent_stop_ids(copy.path_length_material->stops, current_stops);
    assign_independent_profile_ids(copy.path_length_material->noise.remap,
        current && current->path_length_material ? &current->path_length_material->noise.remap : nullptr);
  }
  return copy;
}

}  // namespace

#include "style_animation_copy.inc"
#include "brush_settings_restore.inc"

std::string_view appearance_entry_kind_name(AppearanceEntryKind value) noexcept {
  return value == AppearanceEntryKind::fill ? "fill" : "stroke";
}

std::optional<AppearanceEntryKind> parse_appearance_entry_kind(
    std::string_view value) noexcept {
  if (value == "fill") return AppearanceEntryKind::fill;
  if (value == "stroke") return AppearanceEntryKind::stroke;
  return std::nullopt;
}

bool valid_appearance_entry(const AppearanceEntry& value) noexcept {
  if (appearance_part_name(value.part).empty()) return false;
  double previous_width_position = -1.0;
  const bool valid_width_profile = std::ranges::all_of(
      value.stroke_width_profile, [&](const StrokeWidthKnot& knot) {
        const bool valid = is_uuid_v7(knot.id.text()) &&
            (knot.contour.empty() || is_uuid_v7(knot.contour.text())) &&
            std::ranges::count(value.stroke_width_profile, knot.id,
                               &StrokeWidthKnot::id) == 1 &&
            is_finite(knot.position) && is_finite(knot.left) && is_finite(knot.right) &&
            knot.position >= 0.0 && knot.position <= 1.0 &&
            knot.left >= 0.0 && knot.right >= 0.0 &&
            knot.position >= previous_width_position;
        previous_width_position = knot.position;
        return valid;
      });
  return valid_brush(value) && valid_color(value.color) && is_uuid_v7(value.id.text()) && is_finite(value.stroke_width) &&
      value.stroke_width >= 0.0 && valid_width_profile &&
      is_finite(value.stroke_pressure_influence) &&
      value.stroke_pressure_influence >= 0.0 &&
      value.stroke_pressure_influence <= 1.0 &&
      is_finite(value.miter_limit) && value.miter_limit >= 1.0 &&
      is_finite(value.dash_offset) && std::ranges::all_of(value.dash_pattern, [&](const StrokeDashPart& part) {
        return is_finite(part.length) && part.length > 0.0 && is_uuid_v7(part.id.text()) &&
            std::ranges::count(value.dash_pattern,part.id,&StrokeDashPart::id)==1;
      }) && is_finite(value.opacity) && value.opacity >= 0.0 && value.opacity <= 1.0 &&
      is_public_blend_mode(value.blend_mode) &&
      valid_fill_material(value.material) &&
      (value.kind == AppearanceEntryKind::fill ||
       value.material.type == FillMaterialType::solid) &&
      (!value.path_length_material ||
       (value.kind == AppearanceEntryKind::stroke &&
        valid_path_length_material(*value.path_length_material)));
}

const std::vector<ObjectAppearanceIntent>& AppearanceFamily::appearances() const noexcept {
  return doc().appearances_;
}

const std::vector<StyleTagIntent>& AppearanceFamily::style_tags() const noexcept {
  return doc().style_tags_;
}

const std::vector<StyleDefinitionIntent>& AppearanceFamily::style_definitions() const noexcept {
  return doc().style_definitions_;
}

const StyleTagIntent* AppearanceFamily::find_style_tag(const Uuid& id) const noexcept {
  const auto found = std::ranges::find(doc().style_tags_, id, &StyleTagIntent::id);
  return found == doc().style_tags_.end() ? nullptr : &*found;
}

const StyleDefinitionIntent* AppearanceFamily::find_style_definition(const Uuid& id) const noexcept {
  const auto found = std::ranges::find(doc().style_definitions_, id, &StyleDefinitionIntent::id);
  return found == doc().style_definitions_.end() ? nullptr : &*found;
}

const std::vector<AppearanceEntry>* AppearanceFamily::appearance_entries(
    const AppearanceTarget& target) const noexcept {
  if (target.kind == AppearanceOwnerKind::base) {
    const auto* appearance = appearance_of(target.id);
    return appearance ? &appearance->base_entries : nullptr;
  }
  if (target.kind == AppearanceOwnerKind::graph_node) {
    const auto* member = graph_appearance_member(doc(), target.id, target.node);
    return member ? &member->rasterize_appearance : nullptr;
  }
  const auto* definition = find_style_definition(target.id);
  return definition ? &definition->entries : nullptr;
}

std::size_t AppearanceFamily::style_owner_count(const Uuid& definition) const noexcept {
  std::unordered_set<std::string> owners;
  for (const auto& tag : doc().style_tags_) {
    if (tag.definition == definition) owners.insert(tag.owner.text());
  }
  return owners.size();
}

std::vector<Uuid> AppearanceFamily::style_owners(const Uuid& definition) const {
  std::vector<Uuid> result;
  for (const auto& tag : doc().style_tags_) {
    if (tag.definition == definition) append_unique(result, tag.owner);
  }
  return result;
}

void AppearanceFamily::add_default_appearance(const Uuid& owner, const FillIntent& fill,
                                              bool enabled) {
  doc().append(doc().appearances_, {owner, {from_fill(fill, enabled)}, {}});
}

void AppearanceFamily::add_default_appearance(const Uuid& owner, const StrokeIntent& stroke,
                                              bool enabled) {
  doc().append(doc().appearances_, {owner, {from_stroke(stroke, enabled)}, {}});
}

void AppearanceFamily::migrate_legacy_appearances() {
  for (const auto& value : doc().blends_)
    if (!appearance_of(value.id))
      doc().append(doc().appearances_, ObjectAppearanceIntent{value.id, {}, {}});
  for (const auto& value : doc().generate_modifiers_) {
    if ((value.kind != GenerateModifierKind::path_outline &&
         value.kind != GenerateModifierKind::edge_highlight &&
         value.kind != GenerateModifierKind::extrude &&
         value.kind != GenerateModifierKind::connect_nearest &&
         value.kind != GenerateModifierKind::point_loom && !is_growth_kind(value.kind)) ||
        appearance_of(value.id))
      continue;
    AppearanceEntry fill = from_fill(
        value.kind == GenerateModifierKind::extrude
            ? value.tertiary_fill : value.primary_fill,
        true);
    fill.id = make_uuid_v7();
    AppearanceEntry stroke;
    stroke.id = make_uuid_v7();
    stroke.kind = AppearanceEntryKind::stroke;
    const bool connects_points =
        value.kind == GenerateModifierKind::connect_nearest ||
        value.kind == GenerateModifierKind::point_loom || is_growth_kind(value.kind);
    fill.enabled = !connects_points;
    stroke.enabled = connects_points;
    stroke.color = connects_points ? value.primary_fill.color
                                    : StrokeIntent{}.color;
    doc().append(doc().appearances_, {value.id, {fill, stroke}, {}});
  }
}

Uuid AppearanceFamily::add_appearance_entry(const AppearanceTarget& target,
                                            AppearanceEntryKind kind, std::size_t index,
                                            AppearancePart part) {
  if (target.kind != AppearanceOwnerKind::style_definition &&
      doc().effective_lock(target.id, LockScope::hierarchy)) return {};
  if (target.kind == AppearanceOwnerKind::style_definition &&
      std::ranges::any_of(style_owners(target.id), [&](const Uuid& owner) {
        return doc().effective_lock(owner, LockScope::hierarchy);
      })) return {};
  // A Live Fill draws its region with its own entries; one the Fill tool made has no stack yet.
  if (const auto* group = target.kind == AppearanceOwnerKind::base ? doc().find_group(target.id) : nullptr;
      group && group->live_paint && !appearance_of(target.id))
    doc().append(doc().appearances_, {target.id, {}, {}});
  auto* entries = mutable_appearance_entries(target);
  if (!entries) return {};
  AppearanceEntry entry;
  entry.id = make_uuid_v7();
  entry.kind = kind;
  entry.part = part;
  if (kind == AppearanceEntryKind::stroke) entry.color = StrokeIntent{}.color;
  entries->insert(entries->begin() + static_cast<std::ptrdiff_t>(
      insertion_index(index, entries->size())), entry);
  std::vector<Uuid> changed;
  if (target.kind != AppearanceOwnerKind::style_definition) {
    changed.push_back(target.id);
  } else {
    changed = style_owners(target.id);
  }
  doc().mark_changed(std::move(changed), false);
  return entry.id;
}

Uuid AppearanceFamily::duplicate_appearance_entry(const AppearanceTarget& target,
                                                  const Uuid& entry, std::size_t index) {
  const auto owners=target.kind!=AppearanceOwnerKind::style_definition ? std::vector<Uuid>{target.id} : style_owners(target.id);
  if(std::ranges::any_of(owners,[&](const auto& owner) {
    return doc().effective_lock(owner,LockScope::hierarchy) || doc().effective_lock(owner,LockScope::full_branch);
  })) return {};
  auto* entries = mutable_appearance_entries(target);
  if (!entries) return {};
  const auto found = std::ranges::find(*entries, entry, &AppearanceEntry::id);
  if (found == entries->end()) return {};
  AppearanceEntry copy = *found;
  std::unordered_map<std::string,Uuid> ids;
  const auto renew=[&](Uuid& id) {const auto next=make_uuid_v7(); ids.emplace(id.text(),next); id=next;};
  renew(copy.id);
  for (auto& stop : copy.material.stops) renew(stop.id);
  for (auto& point : copy.material.freeform_points) renew(point.id);
  for (auto& point : copy.material.noise.remap) renew(point.id);
  for (auto& point : copy.stroke_width_profile) renew(point.id);
  for (auto& part : copy.dash_pattern) renew(part.id);
  if (copy.path_length_material) {
    for (auto& stop : copy.path_length_material->stops) renew(stop.id);
    for (auto& point : copy.path_length_material->noise.remap) renew(point.id);
  }
  const auto default_index = static_cast<std::size_t>(found - entries->begin()) + 1;
  // Canonical entry/component tracks share the same identity remapper as Styles.
  doc().clone_appearance_animation(target.id,target.id,ids);
  entries->insert(entries->begin() + static_cast<std::ptrdiff_t>(
      insertion_index(index == append_index ? default_index : index, entries->size())), copy);
  auto changed = target.kind != AppearanceOwnerKind::style_definition
      ? std::vector<Uuid>{target.id} : style_owners(target.id);
  doc().mark_changed(std::move(changed), false);
  return copy.id;
}

bool AppearanceFamily::delete_appearance_entry(const AppearanceTarget& target,
                                               const Uuid& entry) noexcept {
  if (target.kind != AppearanceOwnerKind::style_definition &&
      doc().effective_lock(target.id, LockScope::hierarchy)) return false;
  auto* entries = mutable_appearance_entries(target);
  if (!entries) return false;
  const auto old_size = entries->size();
  std::erase_if(*entries, [&](const auto& value) { return value.id == entry; });
  if (entries->size() == old_size) return false;
  auto changed = target.kind != AppearanceOwnerKind::style_definition
      ? std::vector<Uuid>{target.id} : style_owners(target.id);
  doc().mark_changed(std::move(changed), false);
  return true;
}

bool AppearanceFamily::move_appearance_entry(const AppearanceTarget& target,
                                             const Uuid& entry, std::size_t index) noexcept {
  if (target.kind != AppearanceOwnerKind::style_definition &&
      doc().effective_lock(target.id, LockScope::hierarchy)) return false;
  auto* entries = mutable_appearance_entries(target);
  if (!entries || entries->empty() || index >= entries->size()) return false;
  const auto found = std::ranges::find(*entries, entry, &AppearanceEntry::id);
  if (found == entries->end()) return false;
  const auto old = static_cast<std::size_t>(found - entries->begin());
  if (old == index) return false;
  auto moved = *found;
  entries->erase(found);
  entries->insert(entries->begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  auto changed = target.kind != AppearanceOwnerKind::style_definition
      ? std::vector<Uuid>{target.id} : style_owners(target.id);
  doc().mark_changed(std::move(changed), false);
  return true;
}

bool AppearanceFamily::apply_appearance_entry(const Uuid& owner,
                                              const AppearanceEntry& source,
                                              const Uuid& node) {
  if (!valid_appearance_entry(source) ||
      doc().effective_lock(owner, LockScope::hierarchy)) return false;
  std::vector<AppearanceEntry>* entries{};
  if (node.empty()) {
    auto* appearance = mutable_appearance_of(owner);
    if (!appearance || !drawable(doc(), owner)) return false;
    entries = &appearance->base_entries;
  } else {
    entries = mutable_appearance_entries({AppearanceOwnerKind::graph_node, owner, node});
    if (!entries) return false;
  }

  auto found = std::ranges::find(*entries, source.kind, &AppearanceEntry::kind);
  const AppearanceEntry* current = found == entries->end() ? nullptr : &*found;
  AppearanceEntry copy = independent_entry_copy(source, current);
  if (current && copy == *current) return false;
  if (found == entries->end())
    entries->push_back(std::move(copy));
  else
    *found = std::move(copy);
  doc().mark_changed({owner}, false);
  return true;
}

bool AppearanceFamily::set_appearance_properties(
    const std::vector<AppearanceEntrySelection>& selections,
    const AppearanceProperties& properties) noexcept {
  if (!valid_brush_patch(properties) || (properties.color && !valid_color(*properties.color))) return false;
  const auto valid_mode=[](const auto& patch) {
    using T=typename std::remove_cvref_t<decltype(patch)>::value_type;
    if constexpr(std::is_enum_v<T>) return !patch || !stroke_animation_mode_name(*patch).empty();
    else return true;
  };
#define STROKE_FIELD(MEMBER,LOW,HIGH) if(!valid_mode(properties.MEMBER)) return false;
#include "vecto/core/stroke_animation_fields.inc"
#undef STROKE_FIELD
  if (selections.empty() || (!has_stroke_animation_patch(properties) && !properties.brush_art && !properties.enabled && !properties.color &&
      !properties.stroke_width && !properties.stroke_width_profile &&
      !properties.stroke_pressure_influence &&
      !properties.stroke_alignment && !properties.stroke_cap &&
      !properties.stroke_join && !properties.miter_limit && !has_dash_animation_patch(properties) &&
      !properties.dash_offset && !properties.opacity && !properties.blend_mode && !properties.overprint)) return false;
  const bool invalid_width_profile = properties.stroke_width_profile &&
      !std::ranges::all_of(*properties.stroke_width_profile,
          [&, previous = -1.0](const StrokeWidthKnot& knot) mutable {
            const bool valid = is_uuid_v7(knot.id.text()) &&
                (knot.contour.empty() || is_uuid_v7(knot.contour.text())) &&
                std::ranges::count(*properties.stroke_width_profile, knot.id,
                                   &StrokeWidthKnot::id) == 1 &&
                is_finite(knot.position) && is_finite(knot.left) &&
                is_finite(knot.right) && knot.position >= 0.0 &&
                knot.position <= 1.0 && knot.left >= 0.0 && knot.right >= 0.0 &&
                knot.position >= previous;
            previous = knot.position;
            return valid;
          });
  if ((properties.stroke_width && (!is_finite(*properties.stroke_width) ||
                                   *properties.stroke_width < 0.0)) ||
      invalid_width_profile ||
      ((properties.dash_pattern.has_value()+properties.dash_edit.has_value()+properties.dash_count_delta.has_value())>1) ||
      (properties.dash_edit && (!is_finite(properties.dash_edit->length) || properties.dash_edit->length<=0.0)) ||
      (properties.dash_count_delta && *properties.dash_count_delta!=1 && *properties.dash_count_delta!=-1) ||
      (properties.stroke_pressure_influence &&
       (!is_finite(*properties.stroke_pressure_influence) ||
        *properties.stroke_pressure_influence < 0.0 ||
        *properties.stroke_pressure_influence > 1.0)) ||
      (properties.miter_limit && (!is_finite(*properties.miter_limit) ||
                                  *properties.miter_limit < 1.0)) ||
      (properties.dash_offset && !is_finite(*properties.dash_offset)) ||
      (properties.dash_pattern && !std::ranges::all_of(*properties.dash_pattern, [](double part) {
        return is_finite(part) && part > 0.0;
      })) ||
      (properties.opacity && (!is_finite(*properties.opacity) ||
                              *properties.opacity < 0.0 || *properties.opacity > 1.0)) ||
      (properties.blend_mode && !is_public_blend_mode(*properties.blend_mode)))
    return false;

  struct Located { AppearanceTarget target; AppearanceEntry* entry; };
  std::vector<Located> located;
  std::unordered_set<std::string> unique;
  for (const auto& selection : selections) {
    auto* entries = mutable_appearance_entries(selection.target);
    if (!entries) return false;
    auto found = std::ranges::find(*entries, selection.entry, &AppearanceEntry::id);
    if (found == entries->end()) return false;
    const auto owners=selection.target.kind!=AppearanceOwnerKind::style_definition
        ? std::vector<Uuid>{selection.target.id} : style_owners(selection.target.id);
    if(std::ranges::any_of(owners,[&](const Uuid& owner) {
      return doc().effective_lock(owner,LockScope::full_branch) || doc().effective_lock(owner,LockScope::hierarchy);
    })) return false;
    if(properties.dash_edit && properties.dash_edit->index>=found->dash_pattern.size()) return false;
    if (properties.brush_behavior || !properties.brush_edits.empty() || !properties.brush_structure.empty()) {
      auto brush = properties.brush_behavior.value_or(found->brush_behavior.get());
      for (const auto& edit : properties.brush_structure) if (!apply_brush_structure(brush, edit)) return false;
      for (const auto& edit : properties.brush_edits) if (!apply_brush_edit(brush, edit)) return false;
      if (!valid_brush_behavior(brush)) return false;
      // Layer/point removal cannot orphan even a disabled animation track.
      bool orphan=false;
      for_each_brush_component(found->brush_behavior.get(),[&](const std::string& field,const auto&) {
        if(!visit_brush_component(brush,field,[](const auto&,double,double){return true;}) &&
            doc().find_base_animation_track(selection.target.id,stroke_animation_property(found->id,field)))orphan=true;
      });
      if(orphan)return false;
    }
    if ((has_stroke_animation_patch(properties) || properties.brush_art || properties.stroke_width || properties.stroke_width_profile ||
         properties.stroke_pressure_influence || properties.stroke_alignment ||
         properties.stroke_cap || properties.stroke_join || properties.miter_limit || has_dash_animation_patch(properties) ||
         properties.dash_offset) && found->kind != AppearanceEntryKind::stroke) return false;
    const std::string key = std::to_string(static_cast<unsigned>(selection.target.kind)) + '|' +
        selection.target.id.text() + '|' + selection.entry.text();
    if (unique.insert(key).second) located.push_back({selection.target, &*found});
  }
  bool changed_any = false;
  std::vector<Uuid> changed;
  std::vector<Uuid> bases;
  for (auto& value : located) {
    auto before = *value.entry;
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (properties.MEMBER) value.entry->MEMBER = *properties.MEMBER;
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
    if (properties.brush_secondary_color) value.entry->brush_secondary_color = *properties.brush_secondary_color;
    if (properties.brush_art) value.entry->brush_art = *properties.brush_art;
    if (properties.brush_behavior) value.entry->brush_behavior = *properties.brush_behavior;
    for (const auto& edit : properties.brush_structure) (void)apply_brush_structure(value.entry->brush_behavior.write(), edit);
    for (const auto& edit : properties.brush_edits) (void)apply_brush_edit(value.entry->brush_behavior.write(), edit);
    if (properties.enabled) {
      value.entry->enabled = *properties.enabled;
      // Enabling an authored zero-width Stroke through any enable control must
      // make it visible. Explicit width edits still retain zero while staging.
      if (*properties.enabled && !properties.stroke_width &&
          value.entry->kind == AppearanceEntryKind::stroke && value.entry->stroke_width == 0.0)
        value.entry->stroke_width = 3.0;
    }
    if (properties.color) value.entry->color = *properties.color;
    if (properties.stroke_width) value.entry->stroke_width = *properties.stroke_width;
    if (properties.stroke_width_profile)
      value.entry->stroke_width_profile = *properties.stroke_width_profile;
    if (properties.stroke_pressure_influence)
      value.entry->stroke_pressure_influence = *properties.stroke_pressure_influence;
    if (properties.stroke_alignment) value.entry->stroke_alignment = *properties.stroke_alignment;
    if (properties.stroke_cap) value.entry->stroke_cap = *properties.stroke_cap;
    if (properties.stroke_fit_endpoints) value.entry->stroke_fit_endpoints = *properties.stroke_fit_endpoints;
    if (properties.stroke_join) value.entry->stroke_join = *properties.stroke_join;
    if (properties.miter_limit) value.entry->miter_limit = *properties.miter_limit;
    auto& parts=value.entry->dash_pattern;
    if(properties.dash_pattern) {
      parts.resize(properties.dash_pattern->size());
      for(std::size_t i=0;i<parts.size();++i) parts[i].length=(*properties.dash_pattern)[i];
    }
    if(properties.dash_edit) parts[properties.dash_edit->index].length=properties.dash_edit->length;
    if(properties.dash_count_delta) {
      if(*properties.dash_count_delta==1) parts.push_back({parts.empty() ? 8.0 : 4.0});
      else if(!parts.empty()) parts.pop_back();
    }
    if (properties.dash_offset) value.entry->dash_offset = *properties.dash_offset;
    if (properties.opacity) value.entry->opacity = *properties.opacity;
    if (properties.blend_mode) value.entry->blend_mode = *properties.blend_mode;
    if (properties.overprint) value.entry->overprint = *properties.overprint;
    changed_any |= before != *value.entry;
    if (value.target.kind == AppearanceOwnerKind::base) {
      append_unique(changed, value.target.id);
      append_unique(bases, value.target.id);
    } else if (value.target.kind == AppearanceOwnerKind::graph_node) {
      append_unique(changed, value.target.id);
    } else {
      for (const auto& owner : style_owners(value.target.id)) append_unique(changed, owner);
    }
  }
  if (!changed_any) return has_stroke_animation_patch(properties) || has_appearance_compositing_patch(properties) || properties.stroke_width_profile.has_value() || has_dash_animation_patch(properties);
  doc().mark_changed(std::move(changed), false);
  return true;
}

Uuid AppearanceFamily::add_style_tag(const Uuid& owner, std::size_t index) {
  if (doc().effective_lock(owner, LockScope::hierarchy)) return {};
  auto* appearance = mutable_appearance_of(owner);
  if (!appearance || !drawable(doc(), owner)) return {};
  StyleDefinitionIntent definition;
  definition.id = make_uuid_v7();
  AppearanceEntry entry;
  entry.id = make_uuid_v7();
  definition.entries.push_back(entry);
  StyleTagIntent tag{make_uuid_v7(), owner, definition.id, true};
  doc().style_definitions_.push_back(std::move(definition));
  doc().style_tags_.push_back(tag);
  appearance->style_tags.insert(appearance->style_tags.begin() +
      static_cast<std::ptrdiff_t>(insertion_index(index, appearance->style_tags.size())), tag.id);
  doc().mark_changed({owner}, false);
  return tag.id;
}

bool AppearanceFamily::move_style_tag(const Uuid& tag_id, const Uuid& owner,
                                      std::size_t index) {
  const auto* tag_record = find_style_tag(tag_id);
  const auto* existing = mutable_appearance_of(owner);
  if (!tag_record || !compatible_tag(doc(), tag_id, owner) ||
      index > (existing ? existing->style_tags.size() : 0) ||
      doc().effective_lock(owner, LockScope::hierarchy) ||
      doc().effective_lock(tag_record->owner, LockScope::hierarchy)) return false;
  const auto* source_record = mutable_appearance_of(tag_record->owner);
  if (!source_record || std::ranges::find(source_record->style_tags, tag_id) == source_record->style_tags.end())
    return false;
  // An FX-only owner such as a plain Null acquires its appearance lazily, as Add FX does.
  if (!existing) doc().append(doc().appearances_, ObjectAppearanceIntent{owner, {}, {}});
  auto* tag = doc().mutable_find<StyleTagIntent>(tag_id);
  auto* target = mutable_appearance_of(owner);
  auto* source = mutable_appearance_of(tag->owner);
  const auto found = std::ranges::find(source->style_tags, tag_id);
  const Uuid old_owner = tag->owner;
  std::size_t adjusted = index;
  if (source == target && static_cast<std::size_t>(found - source->style_tags.begin()) < index)
    --adjusted;
  if (source == target && static_cast<std::size_t>(found - source->style_tags.begin()) == adjusted)
    return false;
  source->style_tags.erase(found);
  adjusted = std::min(adjusted, target->style_tags.size());
  target->style_tags.insert(target->style_tags.begin() + static_cast<std::ptrdiff_t>(adjusted), tag_id);
  tag->owner = owner;
  for (auto& branch : doc().fx_branch_sources_)
    if (branch.owner == old_owner && branch.definition == tag->definition) branch.owner = owner;
  if (old_owner != owner)
    for (auto& track : doc().mutable_animation_tracks())
      if (track.owner == old_owner && track.property.starts_with("audio_chain." + tag_id.text() + ".")) track.owner = owner;
  std::vector<Uuid> changed{old_owner};
  append_unique(changed, owner);
  doc().mark_changed(std::move(changed), false);
  return true;
}

Uuid AppearanceFamily::copy_style_tag(const Uuid& tag_id, const Uuid& owner,
                                      std::size_t index) {
  const auto* source_tag = find_style_tag(tag_id);
  const auto* source_definition = source_tag
      ? find_style_definition(source_tag->definition) : nullptr;
  if (!source_tag || !source_definition || !compatible_tag(doc(), tag_id, owner) ||
      doc().effective_lock(owner, LockScope::hierarchy)) return {};
  // An FX-only owner such as a plain Null acquires its appearance lazily, as Add FX does.
  if (!mutable_appearance_of(owner)) doc().append(doc().appearances_, ObjectAppearanceIntent{owner, {}, {}});
  auto* target = mutable_appearance_of(owner);
  auto definition = doc().clone_style_definition(*source_definition);
  StyleTagIntent tag{make_uuid_v7(), owner, definition.id, source_tag->enabled};
  doc().clone_appearance_animation(source_tag->owner, owner, {{tag_id.text(), tag.id}}, false, true);
  doc().style_definitions_.push_back(std::move(definition));
  doc().style_tags_.push_back(tag);
  target->style_tags.insert(target->style_tags.begin() +
      static_cast<std::ptrdiff_t>(insertion_index(index, target->style_tags.size())), tag.id);
  doc().mark_changed({owner}, false);
  return tag.id;
}

Uuid AppearanceFamily::link_style_tag(const Uuid& tag_id, const Uuid& owner,
                                      std::size_t index) {
  const auto* source_tag = find_style_tag(tag_id);
  if (!source_tag || !find_style_definition(source_tag->definition) ||
      !compatible_tag(doc(), tag_id, owner) || doc().effective_lock(owner, LockScope::hierarchy)) return {};
  // An FX-only owner such as a plain Null acquires its appearance lazily, as Add FX does.
  if (!mutable_appearance_of(owner)) doc().append(doc().appearances_, ObjectAppearanceIntent{owner, {}, {}});
  auto* target = mutable_appearance_of(owner);
  StyleTagIntent tag{make_uuid_v7(), owner, source_tag->definition, source_tag->enabled};
  doc().clone_appearance_animation(source_tag->owner, owner, {{tag_id.text(), tag.id}}, false, true);
  doc().style_tags_.push_back(tag);
  target->style_tags.insert(target->style_tags.begin() +
      static_cast<std::ptrdiff_t>(insertion_index(index, target->style_tags.size())), tag.id);
  doc().mark_changed({owner}, false);
  return tag.id;
}

bool AppearanceFamily::make_style_unique(const Uuid& tag_id) noexcept {
  auto* tag = doc().mutable_find<StyleTagIntent>(tag_id);
  const auto* source = tag ? find_style_definition(tag->definition) : nullptr;
  if (!tag || !source || (source->audio_fx
      ? std::ranges::count(doc().style_tags_, tag->definition, &StyleTagIntent::definition) <= 1
      : style_owner_count(tag->definition) <= 1) ||
      doc().effective_lock(tag->owner, LockScope::hierarchy)) return false;
  auto definition = doc().clone_style_definition(*source);
  tag->definition = definition.id;
  doc().style_definitions_.push_back(std::move(definition));
  doc().mark_changed({tag->owner}, false);
  return true;
}

bool AppearanceFamily::delete_style_tag(const Uuid& tag_id) noexcept {
  const auto* tag = find_style_tag(tag_id);
  if (!tag || doc().effective_lock(tag->owner, LockScope::hierarchy)) return false;
  const Uuid owner = tag->owner;
  const Uuid definition = tag->definition;
  auto* appearance = mutable_appearance_of(owner);
  if (!appearance) return false;
  std::erase(appearance->style_tags, tag_id);
  doc().style_tags_.erase_if([&](const auto& value) { return value.id == tag_id; });
  if (std::ranges::none_of(doc().style_tags_, [&](const auto& value) {
        return value.definition == definition;
      })) {
    doc().style_definitions_.erase_if([&](const auto& value) { return value.id == definition; });
  }
  doc().mark_changed({owner}, false);
  return true;
}

bool AppearanceFamily::set_style_tag_enabled(const Uuid& tag_id, bool enabled) noexcept {
  auto* tag = doc().mutable_find<StyleTagIntent>(tag_id);
  if (!tag || tag->enabled == enabled) return false;
  tag->enabled = enabled;
  doc().mark_changed({tag->owner}, false);
  return true;
}

void AppearanceFamily::erase_appearances(const std::vector<Uuid>& owners) noexcept {
  std::vector<Uuid> removed_tags;
  for (const auto& appearance : doc().appearances_) {
    if (std::ranges::find(owners, appearance.owner) == owners.end()) continue;
    removed_tags.insert(removed_tags.end(), appearance.style_tags.begin(),
                        appearance.style_tags.end());
  }
  doc().erase_where(doc().appearances_, [&](const auto& value) {
    return std::ranges::find(owners, value.owner) != owners.end();
  });
  doc().style_tags_.erase_if([&](const auto& value) {
    return std::ranges::find(removed_tags, value.id) != removed_tags.end();
  });
  doc().style_definitions_.erase_if([&](const auto& definition) {
    return std::ranges::none_of(doc().style_tags_, [&](const auto& tag) {
      return tag.definition == definition.id;
    });
  });
}

bool Document::clone_appearance(const Uuid& source, const Uuid& target,
    bool link_definitions, const Document* origin, CopyIds* transfer_ids, bool link_audio_chains) {
  const auto& source_document = origin ? *origin : *this;
  const auto* source_appearance = source_document.appearance.appearance_of(source);
  if (!source_appearance || appearance.appearance_of(target)) return false;
  ObjectAppearanceIntent copy;
  copy.owner = target;
  copy.base_entries = source_appearance->base_entries;
  std::unordered_map<std::string, Uuid> component_ids;
  const auto renew = [&](Uuid& id) {
    const auto next = make_uuid_v7();
    component_ids.emplace(id.text(), next);
    id = next;
  };
  for (auto& entry : copy.base_entries) {
    renew(entry.id);
    for (auto& stop : entry.material.stops) renew(stop.id);
    for (auto& point : entry.material.freeform_points) renew(point.id);
    for (auto& point : entry.material.noise.remap) renew(point.id);
    for (auto& point : entry.stroke_width_profile) renew(point.id);
    for (auto& part : entry.dash_pattern) renew(part.id);
    if (entry.path_length_material) {
      for (auto& stop : entry.path_length_material->stops) renew(stop.id);
      for (auto& point : entry.path_length_material->noise.remap) renew(point.id);
    }
  }
  std::unordered_map<std::string, Uuid> definitions;
  for (const auto& source_tag_id : source_appearance->style_tags) {
    const auto* source_tag = source_document.appearance.find_style_tag(source_tag_id);
    if (!source_tag) return false;
    Uuid definition_id = source_tag->definition;
    if (!link_definitions && !(link_audio_chains && audio_fx_definition(source_document, source_tag_id) &&
        appearance.find_style_definition(definition_id))) {
      auto& shared = transfer_ids ? *transfer_ids : definitions;
      const auto known = shared.find(source_tag->definition.text());
      if (known != shared.end()) {
        definition_id = known->second;
        definitions.emplace(source_tag->definition.text(), definition_id);
      } else {
        const auto* source_definition = source_document.appearance.find_style_definition(source_tag->definition);
        if (!source_definition) return false;
        auto definition = clone_style_definition(*source_definition, origin, transfer_ids);
        definition_id = definition.id;
        definitions.emplace(source_tag->definition.text(), definition_id);
        style_definitions_.push_back(std::move(definition));
      }
    }
    StyleTagIntent tag{make_uuid_v7(), target, definition_id, source_tag->enabled};
    component_ids.emplace(source_tag_id.text(), tag.id);
    copy.style_tags.push_back(tag.id);
    style_tags_.push_back(std::move(tag));
  }
#include "mask_copy_targets.inc"
  append(appearances_, std::move(copy));
  if (transfer_ids) transfer_ids->insert(component_ids.begin(), component_ids.end());
  clone_appearance_animation(source, target, component_ids, false, true, origin);
  return true;
}

std::vector<AppearanceEntry>* AppearanceFamily::mutable_appearance_entries(const AppearanceTarget& target) {
  if (target.kind == AppearanceOwnerKind::base) {
    auto* appearance = mutable_appearance_of(target.id);
    return appearance ? &appearance->base_entries : nullptr;
  }
  if (target.kind == AppearanceOwnerKind::graph_node) {
    if (!graph_appearance_member(doc(), target.id, target.node)) return nullptr;
    // A node named by its placement path sits inside a Node Group: the definition holds it.
    const auto holder = graph_member_holder(doc(), target.id, target.node);
    auto* effects = mutable_effect_list_of(doc(), holder.owner, holder.node);
    if (!effects) return nullptr;
    const auto found = std::ranges::find(*effects, holder.node, &EffectEntry::id);
    return found != effects->end() ? &found->rasterize_appearance : nullptr;
  }
  auto* definition = doc().mutable_find<StyleDefinitionIntent>(target.id);
  return definition ? &definition->entries : nullptr;
}

std::vector<EffectEntry>* EffectFamily::mutable_effect_entries(const Uuid& style_or_definition) {
  auto* definition = doc().mutable_find<StyleDefinitionIntent>(style_or_definition);
  if (const auto* tag = definition ? nullptr : doc().appearance.find_style_tag(style_or_definition))
    definition = doc().mutable_find<StyleDefinitionIntent>(tag->definition);
  return definition ? &definition->effects : nullptr;
}

}  // namespace vecto::core
