#include "automation_effect_fields.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/automation_effect_profiles.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/lens_blur_presets.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/object_capabilities.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/style_commands.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>

// API-015: Style tag, FX stack and FX parameter edits through the desktop's StyleCommands and
// EffectCommands over explicit IDs (docs/slices/API-015-styles-effects.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal range(std::string message) { return {"out_of_range", std::move(message)}; }
constexpr auto kAppend = static_cast<std::size_t>(-1);

// Every tag, definition and FX ID in the document, to report what an edit created.
struct Inventory final {
  std::unordered_set<std::string> tags, definitions, effects;
  explicit Inventory(const Document& document) {
    for (const auto& tag : document.appearance.style_tags()) tags.emplace(tag.id.text());
    for (const auto& definition : document.appearance.style_definitions()) {
      definitions.emplace(definition.id.text());
      for (const auto& effect : definition.effects) effects.emplace(effect.id.text());
    }
  }
};
bool is_style_kind(EffectEditKind kind) { return kind <= EffectEditKind::style_enable; }
}  // namespace

EffectEditReceipt AutomationCommands::edit_effects(const AutomationState& expected, const EffectEditRequest& request) {
  auto& session = editor_.session_;
  EffectEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  const auto locked = [&](const Uuid& id) { return document.effective_lock(id, LockScope::full_branch); };
  // An object that carries FX, unlocked; refusals are recorded per name.
  const auto owner = [&](const std::string& name) -> std::optional<Uuid> {
    const auto found = nodes.find(name);
    if (found == nodes.end()) receipt.refused.push_back({name, {}, "not_found"});
    else if (!object_capabilities(document, found->second).image_effects) receipt.refused.push_back({name, {}, "not_applicable"});
    else if (locked(found->second)) receipt.refused.push_back({name, {}, "locked"});
    else return found->second;
    return std::nullopt;
  };
  const auto find_tag = [&](const std::string& name) -> const StyleTagIntent* {
    const auto& tags = document.appearance.style_tags();
    const auto found = std::ranges::find_if(tags, [&](const StyleTagIntent& tag) { return tag.id.text() == name; });
    return found == tags.end() ? nullptr : &*found;
  };
  // A Style tag or definition: the ID the commands take and the definition.
  const auto find_style = [&](const std::string& name) -> std::optional<std::pair<Uuid, const StyleDefinitionIntent*>> {
    if (const auto* tag = find_tag(name))
      if (const auto* definition = document.appearance.find_style_definition(tag->definition)) return std::pair{tag->id, definition};
    const auto& definitions = document.appearance.style_definitions();
    const auto found = std::ranges::find_if(definitions, [&](const StyleDefinitionIntent& d) { return d.id.text() == name; });
    if (found == definitions.end()) return std::nullopt;
    return std::pair{found->id, &*found};
  };
  // Every owner of an edited definition must be unlocked.
  const auto definition_locked = [&](const StyleDefinitionIntent& definition, const std::string& name) {
    for (const auto& id : document.appearance.style_owners(definition.id))
      if (locked(id)) { receipt.refused.push_back({name, {}, "locked"}); return true; }
    return false;
  };
  const auto tag_count = [&](const Uuid& id) {
    const auto* appearance = document.appearance.appearance_of(id);
    return appearance ? appearance->style_tags.size() : std::size_t{};
  };
  const auto effect_index = [&](const StyleDefinitionIntent& definition, const std::string& effect) -> std::optional<std::size_t> {
    const auto found = std::ranges::find_if(definition.effects, [&](const EffectEntry& e) { return e.id.text() == effect; });
    if (found == definition.effects.end()) return std::nullopt;
    return static_cast<std::size_t>(found - definition.effects.begin());
  };
  const auto no_change = [&] { receipt.committed = true; return finish(); };
  const auto history = session.history_revision;
  const Inventory before(document);
  const auto kind = request.kind;
  ActionResult result{true, {}};

  if (is_style_kind(kind)) {
    const StyleTagIntent* tag = nullptr;
    if (kind != EffectEditKind::style_add) {
      tag = find_tag(request.tag);
      if (!tag) return finish(LifecycleRefusal{"unknown_style", "No Style tag " + request.tag});
      if (locked(tag->owner)) receipt.refused.push_back({request.tag, {}, "locked"});
    }
    std::optional<Uuid> target;
    if (kind == EffectEditKind::style_add || kind == EffectEditKind::style_link || kind == EffectEditKind::style_copy ||
        kind == EffectEditKind::style_move)
      target = owner(request.target);
    if (!receipt.refused.empty()) return refused();
    if (target) {
      const auto count = tag_count(*target);
      const bool reorder = kind == EffectEditKind::style_move && tag->owner == *target;
      if (kind == EffectEditKind::style_move && !request.index) return finish(invalid("A Style tag move names its index"));
      if (request.index && *request.index > (reorder ? count - 1 : count)) return finish(range("index is past the last Style tag slot"));
    }
    const auto index = request.index.value_or(kAppend);
    switch (kind) {
      case EffectEditKind::style_add: result = editor_.styles.add_style_tag(*target, index); break;
      case EffectEditKind::style_link: result = editor_.styles.link_style_tag(tag->id, *target, index); break;
      case EffectEditKind::style_copy: result = editor_.styles.copy_style_tag(tag->id, *target, index); break;
      case EffectEditKind::style_move: {
        const auto& tags = document.appearance.appearance_of(tag->owner)->style_tags;
        const auto at = static_cast<std::size_t>(std::ranges::find(tags, tag->id) - tags.begin());
        if (tag->owner == *target && at == index) return no_change();
        result = editor_.styles.move_style_tag(tag->id, *target, index);
        break;
      }
      case EffectEditKind::style_unique: result = editor_.styles.make_style_unique(tag->id); break;
      case EffectEditKind::style_remove: result = editor_.styles.delete_style_tag(tag->id); break;
      default:
        if (tag->enabled == request.enabled) return no_change();
        result = editor_.styles.set_style_tag_enabled(tag->id, request.enabled);
        break;
    }
  } else if (kind == EffectEditKind::add) {
    if (request.type == EffectType::unknown) return finish(LifecycleRefusal{"unknown_kind", "Unknown FX kind"});
    if (!effect_catalog()[static_cast<std::size_t>(request.type)].addable)
      return finish(LifecycleRefusal{"unsupported_kind", "Step, FX Baker and OCIO File are not added through automation"});
    Uuid target;
    if (const auto style = find_style(request.target)) {
      if (definition_locked(*style->second, request.target)) return refused();
      if (request.index && *request.index > style->second->effects.size()) return finish(range("index is past the end of the FX stack"));
      target = style->first;
    } else {
      const auto id = owner(request.target);
      if (!id) return refused();
      if (request.index) return finish(invalid("index applies to a Style target; an object's FX are appended"));
      target = *id;
    }
    result = editor_.effects.add_effect(target, request.type, request.index.value_or(kAppend));
  } else if (kind == EffectEditKind::remove_many || kind == EffectEditKind::move_to) {
    if (request.effects.empty() || request.effects.size() > kEffectReferences)
      return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 32 FX"});
    std::vector<EffectSelection> selections;
    for (const auto& ref : request.effects) {
      const auto style = find_style(ref.style);
      if (!style) return finish(LifecycleRefusal{"unknown_style", "No Style tag or definition " + ref.style});
      const auto at = effect_index(*style->second, ref.effect);
      if (!at) return finish(LifecycleRefusal{"unknown_effect", "The Style has no FX " + ref.effect});
      if (definition_locked(*style->second, ref.style)) return refused();
      selections.push_back({style->second->id, style->second->effects[*at].id});
    }
    if (kind == EffectEditKind::remove_many) {
      result = editor_.effects.delete_effects(selections);
    } else {
      Uuid target;
      std::optional<Uuid> anchor;
      if (const auto style = find_style(request.target)) {
        if (definition_locked(*style->second, request.target)) return refused();
        target = style->first;
        if (!request.anchor.empty()) {
          const auto at = effect_index(*style->second, request.anchor);
          if (!at) return finish(LifecycleRefusal{"unknown_effect", "The target Style has no FX " + request.anchor});
          anchor = style->second->effects[*at].id;
        }
      } else {
        const auto id = owner(request.target);
        if (!id) return refused();
        if (!request.anchor.empty()) return finish(invalid("An anchor names an FX of a Style target"));
        target = *id;
      }
      result = editor_.effects.move_effects(selections, anchor, request.after, request.inside, target);
    }
  } else if (kind != EffectEditKind::set) {
    const auto style = find_style(request.effect.style);
    if (!style) return finish(LifecycleRefusal{"unknown_style", "No Style tag or definition " + request.effect.style});
    const auto& definition = *style->second;
    const auto at = effect_index(definition, request.effect.effect);
    if (!at) return finish(LifecycleRefusal{"unknown_effect", "The Style has no FX " + request.effect.effect});
    if (definition_locked(definition, request.effect.style)) return refused();
    const auto effect = definition.effects[*at].id;
    const auto count = definition.effects.size();
    switch (kind) {
      case EffectEditKind::duplicate:
        if (request.index && *request.index > count) return finish(range("index is past the end of the FX stack"));
        result = editor_.effects.duplicate_effect(style->first, effect, request.index.value_or(kAppend));
        break;
      case EffectEditKind::remove: result = editor_.effects.delete_effect(style->first, effect); break;
      case EffectEditKind::move:
        if (!request.index) return finish(invalid("An FX move names its index"));
        if (*request.index > count - 1) return finish(range("index is past the end of the FX stack"));
        if (*request.index == *at) return no_change();
        result = editor_.effects.move_effect(style->first, effect, *request.index);
        break;
      case EffectEditKind::focus_blur_focus_at: {
        if (definition.effects[*at].type != EffectType::focus_blur)
          return finish(LifecycleRefusal{"not_applicable", "Only a Depth of Field FX takes this edit"});
        if (!request.point || !std::isfinite(request.point->first) || !std::isfinite(request.point->second))
          return finish(invalid("focus_blur_focus_at names a finite document point"));
        result = editor_.effects.focus_blur_focus_at({EffectSelection{definition.id, effect}},
                                                     {request.point->first, request.point->second});
        break;
      }
      case EffectEditKind::focus_blur_aperture_preset: {
        if (definition.effects[*at].type != EffectType::focus_blur)
          return finish(LifecycleRefusal{"not_applicable", "Only a Depth of Field FX takes this edit"});
        const auto preset = std::ranges::find(lens_blur_preset_names, request.preset);
        if (preset == lens_blur_preset_names.end()) {
          std::string names;
          for (const auto name : lens_blur_preset_names) names += (names.empty() ? "" : ", ") + std::string(name);
          return finish(invalid("preset is one of " + names));
        }
        result = editor_.effects.set_focus_blur_aperture_preset(
            {EffectSelection{definition.id, effect}},
            static_cast<std::size_t>(std::distance(lens_blur_preset_names.begin(), preset)));
        break;
      }
      case EffectEditKind::reaction_diffusion_freeze:
      case EffectEditKind::reaction_diffusion_unfreeze: {
        const auto& entry = definition.effects[*at];
        if (entry.type != EffectType::reaction_diffusion || entry.reaction_diffusion.mode != ReactionDiffusionMode::live)
          return finish(LifecycleRefusal{"not_applicable", "Only a Live Reaction Diffusion FX takes this edit"});
        const bool freeze = kind == EffectEditKind::reaction_diffusion_freeze;
        if (freeze && !request.frozen)
          return finish(LifecycleRefusal{"not_applicable", "Nothing has grown yet to freeze"});
        if (!freeze && !entry.reaction_diffusion.frozen) return no_change();
        EffectProperties properties;
        properties.reaction_diffusion.emplace().frozen = freeze ? request.frozen : nullptr;
        result = editor_.effects.set_effect_properties({EffectSelection{definition.id, effect}}, properties);
        break;
      }
      case EffectEditKind::lenia_freeze:
      case EffectEditKind::lenia_unfreeze: {
        const auto& entry = definition.effects[*at];
        if (entry.type != EffectType::lenia || entry.lenia.mode != ReactionDiffusionMode::live)
          return finish(LifecycleRefusal{"not_applicable", "Only a Live Lenia FX takes this edit"});
        const bool freeze = kind == EffectEditKind::lenia_freeze;
        if (freeze && !request.frozen)
          return finish(LifecycleRefusal{"not_applicable", "Nothing has grown yet to freeze"});
        if (!freeze && !entry.lenia.frozen) return no_change();
        EffectProperties properties;
        properties.lenia.emplace().frozen = freeze ? request.frozen : nullptr;
        result = editor_.effects.set_effect_properties({EffectSelection{definition.id, effect}}, properties);
        break;
      }
      case EffectEditKind::set_profile: {
        const auto& entry = definition.effects[*at];
        const auto* curve = find_effect_profile_curve(entry.type, request.profile);
        if (!curve) return finish(LifecycleRefusal{"unknown_curve", "The FX has no curve " + request.profile});
        if (request.replace_values && !curve->replaceable)
          return finish(invalid("Curves channels take no replace_values"));
        // The edit starts from the displayed (current-frame) curve, as the inspector's curve editor does.
        const auto* shown = &entry;
        if (const auto* frame = editor_.session.evaluated_document().appearance.find_style_definition(definition.id)) {
          const auto found = std::ranges::find(frame->effects, effect, &EffectEntry::id);
          if (found != frame->effects.end() && found->type == entry.type) shown = &*found;
        }
        const auto& displayed = *effect_profile_points(*shown, *curve);
        std::vector<SplineProfilePoint> points;
        if (auto refusal = resolve_effect_profile_points(*curve, displayed, request.profile_points, points))
          return finish(std::move(refusal));
        if (points == displayed) return no_change();
        result = editor_.effects.set_effect_properties({EffectSelection{definition.id, effect}},
            effect_profile_edit(*curve, effect, std::move(points), request.replace_values),
            "Edit " + std::string(curve->label));
        break;
      }
      default:
        if (definition.effects[*at].enabled == request.enabled) return no_change();
        result = editor_.effects.set_effect_enabled(style->first, effect, request.enabled);
        break;
    }
  } else {
    if (request.effects.empty() || request.effects.size() > kEffectReferences)
      return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 32 FX"});
    if ((request.parameters.empty() && request.ramp.empty()) || request.parameters.size() > kEffectParameterEdits)
      return finish(LifecycleRefusal{"limit_exceeded", "Give 1 to 48 FX parameters"});
    EffectProperties patch;
    if (!request.ramp.empty()) {
      std::vector<GradientStop> stops;
      for (auto stop : request.ramp) {
        stop.id = make_uuid_v7();
        stops.push_back(std::move(stop));
      }
      if (!valid_noise_texture_stops(stops)) return finish(invalid("The ramp needs 2-256 stops with increasing offsets"));
      patch.texture_stops = std::move(stops);
      patch.texture_stops_replace_values = true;
    }
    // Noise settings go into the patch of the FX's own type, known once the FX are resolved below.
    const auto noise_parameter = [](const std::string& field) {
      return std::ranges::find(effect_noise_fields(), field) != effect_noise_fields().end();
    };
    for (const auto& [field, value] : request.parameters) {
      if (noise_parameter(field)) continue;
      if (auto refusal = write_effect_field(patch, field, value)) return finish(std::move(refusal));
    }
    for (const auto& [field, value] : request.parameters)
      if (auto refusal = effect_source_refusal(document, field, value)) return finish(std::move(refusal));
    if (request.branch_source) {
      const auto& [field, chosen] = *request.branch_source;
      if (std::ranges::find(request.parameters, field, &std::pair<std::string, AnimationValue>::first) == request.parameters.end())
        return finish(invalid("An FX branch names one of the edited source fields"));
      auto branch = chosen;
      if (!valid_fx_branch_source(document, branch)) return finish(invalid("Unknown FX branch output"));
      // The picker's choice: reuse the document's branch source for the same output, else a new one.
      branch.id = make_uuid_v7();
      for (const auto& existing : document.fx_branch_sources())
        if (existing.owner == branch.owner && existing.definition == branch.definition && existing.group == branch.group) branch.id = existing.id;
      patch.branch_source = branch;
      if (auto refusal = write_effect_field(patch, field, std::string(branch.id.text()))) return finish(std::move(refusal));
    }
    std::vector<EffectSelection> selections;
    std::optional<EffectType> noise_owner;
    bool mixed_noise_owners{};
    const auto& catalog = effect_catalog();
    for (const auto& ref : request.effects) {
      const auto style = find_style(ref.style);
      if (!style) return finish(LifecycleRefusal{"unknown_style", "No Style tag or definition " + ref.style});
      const auto at = effect_index(*style->second, ref.effect);
      if (!at) return finish(LifecycleRefusal{"unknown_effect", "The Style has no FX " + ref.effect});
      if (definition_locked(*style->second, ref.style)) continue;
      const auto& entry = style->second->effects[*at];
      const EffectSelection selection{style->second->id, entry.id};
      if (std::ranges::find(selections, selection) != selections.end()) return finish(invalid("An FX is listed twice"));
      selections.push_back(selection);
      if (effect_noise_owner(entry.type)) {
        mixed_noise_owners = mixed_noise_owners || (noise_owner && *noise_owner != entry.type);
        noise_owner = entry.type;
      }
      const auto& parameters = catalog[static_cast<std::size_t>(entry.type)].parameters;
      // An FX Graph node's Mask input settings belong to the entry, not to its kind.
      const bool mask_input = entry.type != EffectType::mask && effect_has_mask_input(entry);
      for (const auto& [field, value] : request.parameters)
        if (std::ranges::none_of(parameters, [&](const EffectParameterInfo& p) { return p.field == field; }) &&
            !(mask_input && std::ranges::find(fx_graph_mask_input_fields(), field) != fx_graph_mask_input_fields().end()))
          receipt.refused.push_back({ref.effect, field, "not_applicable"});
    }
    if (!receipt.refused.empty()) return refused();
    if (std::ranges::any_of(request.parameters, [&](const auto& parameter) { return noise_parameter(parameter.first); })) {
      // One noise patch per edit, as the inspector card sends it: Noise FX and Noise Deform go in separate calls.
      if (mixed_noise_owners) return finish(invalid("Noise settings of Noise and Noise Deform FX are set in separate calls"));
      for (const auto& [field, value] : request.parameters)
        if (noise_parameter(field))
          if (auto refusal = write_effect_field(patch, field, value, noise_owner.value_or(EffectType::noise)))
            return finish(std::move(refusal));
    }
    result = editor_.effects.set_effect_properties(selections, patch);
  }

  if (!result.ok)  // the command's cycle rejection keeps its own message
    return finish(LifecycleRefusal{result.message.find("cyclic dependency") != std::string::npos ? "cycle" : "operation_failed",
                                   result.message});
  const Inventory after(document);
  const auto added = [](const std::unordered_set<std::string>& now, const std::unordered_set<std::string>& then,
                        std::vector<Uuid>& out, const auto& ids) {
    for (const auto& id : ids)
      if (now.contains(std::string(id.text())) && !then.contains(std::string(id.text()))) out.push_back(id);
  };
  std::vector<Uuid> tag_ids, definition_ids, effect_ids;
  for (const auto& tag : document.appearance.style_tags()) tag_ids.push_back(tag.id);
  for (const auto& definition : document.appearance.style_definitions()) {
    definition_ids.push_back(definition.id);
    for (const auto& effect : definition.effects) effect_ids.push_back(effect.id);
  }
  if (kind == EffectEditKind::style_unique) added(after.definitions, before.definitions, receipt.created, definition_ids);
  else if (is_style_kind(kind)) added(after.tags, before.tags, receipt.created, tag_ids);
  else {
    added(after.effects, before.effects, receipt.created, effect_ids);
    if (kind == EffectEditKind::add) added(after.tags, before.tags, receipt.created_styles, tag_ids);
  }
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
