#include "automation_effect_fields.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_capabilities.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>

// API-015: a side-effect free describe of explicit targets' Style tags and FX stacks with parameter base
// values (docs/slices/API-015-styles-effects.md). Edits are in automation_effect_edits.cpp; the parameter
// table access is in automation_effect_fields.cpp.
namespace vecto::core {

StyleDescribeResult AutomationCommands::describe_styles(std::span<const std::string> targets, bool effects) const {
  StyleDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kEffectTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 targets"};
    return result;
  }
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& name : targets) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) result.refused.push_back({name, {}, "not_found"});
    else if (!object_capabilities(document, found->second).image_effects) result.refused.push_back({name, {}, "not_applicable"});
    else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets or targets without FX; nothing was described"};
    return result;
  }
  const auto& catalog = effect_catalog();
  std::size_t described = 0;
  for (const auto& id : ids) {
    StyleTargetDescription item;
    item.id = id;
    const auto* appearance = document.appearance.appearance_of(id);
    if (appearance) item.tag_count = appearance->style_tags.size();
    for (std::size_t t = 0; appearance && t < appearance->style_tags.size() && t < kEffectDescribedTags; ++t) {
      const auto* tag = document.appearance.find_style_tag(appearance->style_tags[t]);
      const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
      if (!definition) continue;
      StyleTagDescription style{tag->id, definition->id, definition->name, tag->enabled,
                                document.appearance.style_owner_count(definition->id), definition->entries.size(),
                                definition->effects.size(), {}};
      if (effects) {
        // The definition's FX tracks, by FX ID text and field.
        std::unordered_map<std::string, std::vector<std::string>> animated;
        for (const auto& track : document.container_animation_tracks()) {
          if (track.owner != definition->id || !track.property.starts_with("effect.")) continue;
          const auto rest = std::string_view(track.property).substr(7);
          const auto dot = rest.find('.');
          if (dot != std::string_view::npos) animated[std::string(rest.substr(0, dot))].emplace_back(rest.substr(dot + 1));
        }
        for (std::size_t i = 0; i < definition->effects.size(); ++i) {
          if (described == kEffectDescribedEffects) { result.effects_truncated = true; break; }
          ++described;
          const auto& entry = definition->effects[i];
          EffectDescription fx{entry.id, i, entry.type, entry.enabled, entry.group, {}};
          const auto keyed = animated.find(std::string(entry.id.text()));
          const auto kind = static_cast<std::size_t>(entry.type);
          if (kind < catalog.size())
            for (const auto& parameter : catalog[kind].parameters) {
              auto value = effect_field_value(entry, parameter.field);
              if (!value) continue;
              const bool is_animated = keyed != animated.end() && std::ranges::find(keyed->second, parameter.field) != keyed->second.end();
              fx.parameters.push_back({parameter.field, std::move(*value), is_animated});
            }
          // An FX Graph node's Mask input settings (its kind's catalog cannot list them).
          if (entry.type != EffectType::mask && effect_has_mask_input(entry))
            for (const auto field : fx_graph_mask_input_fields()) {
              if (std::ranges::find(fx.parameters, field, &EffectParameterValue::field) != fx.parameters.end())
                continue;
              auto value = effect_field_value(entry, field);
              if (!value) continue;
              const bool is_animated = keyed != animated.end() && std::ranges::find(keyed->second, field) != keyed->second.end();
              fx.parameters.push_back({std::string(field), std::move(*value), is_animated});
            }
          style.effects.push_back(std::move(fx));
        }
      }
      item.tags.push_back(std::move(style));
    }
    result.targets.push_back(std::move(item));
  }
  return result;
}

FxBakePlan AutomationCommands::plan_fx_bakes(const AutomationState* expected, std::span<const EffectRef> bakers,
                                             bool bake) const {
  FxBakePlan result;
  result.state = state();
  const auto& session = editor_.session_;
  if (expected) {
    if (auto refusal = edit_precondition(*expected)) { result.refusal = std::move(refusal); return result; }
  } else if (!session.document_open) {
    result.refusal = LifecycleRefusal{"document_closed", "No document is open"};
    return result;
  }
  if (bakers.empty() || bakers.size() > kFxBakers) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 FX Bakers"};
    return result;
  }
  const auto& document = session.document;
  for (const auto& ref : bakers) {
    // A Style tag or definition ID, as API-015 addresses FX.
    const StyleDefinitionIntent* definition = nullptr;
    for (const auto& tag : document.appearance.style_tags())
      if (tag.id.text() == ref.style) definition = document.appearance.find_style_definition(tag.definition);
    if (!definition)
      for (const auto& candidate : document.appearance.style_definitions())
        if (candidate.id.text() == ref.style) definition = &candidate;
    if (!definition) { result.refusal = LifecycleRefusal{"unknown_style", "No Style tag or definition " + ref.style}; return result; }
    const auto entry = std::ranges::find_if(definition->effects, [&](const EffectEntry& e) { return e.id.text() == ref.effect; });
    if (entry == definition->effects.end()) {
      result.refusal = LifecycleRefusal{"unknown_effect", "The Style has no FX " + ref.effect};
      return result;
    }
    if (std::ranges::any_of(result.bakers, [&](const FxBakerTarget& t) { return t.effect == entry->id; }) ||
        std::ranges::any_of(result.refused, [&](const PropertyTargetRefusal& t) { return t.target == ref.effect; })) {
      result.refusal = LifecycleRefusal{"invalid_request", "An FX Baker is listed twice"};
      return result;
    }
    if (entry->type != EffectType::fx_baker) { result.refused.push_back({ref.effect, {}, "not_applicable"}); continue; }
    FxBakerTarget target{ref, definition->id, entry->id, entry->enabled, entry->fx_baker,
                         document.appearance.style_owners(definition->id)};
    if (bake && std::ranges::any_of(target.owners, [&](const Uuid& owner) { return !document.owning_artboard(owner); })) {
      result.refused.push_back({ref.effect, {}, "not_on_artboard"});
      continue;
    }
    result.bakers.push_back(std::move(target));
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "One or more FX are not FX Bakers that can bake; nothing changed"};
    result.bakers.clear();
  }
  return result;
}

}  // namespace vecto::core
