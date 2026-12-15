#include "vecto/core/surface_material.hpp"
#include "vecto/core/automation_commands.hpp"
#include "common_property_subset.hpp"
#include "solved_channel_edits.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/camera_intent.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/transform_prefix_space.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {
// The stored value of an edited property: its authored base, or for the Guide role (GAME-034,
// a static flag rather than an authored channel) the object's flag.
std::optional<AnimationValue> stored_value(const Document& document, const Uuid& id, std::string_view property) {
  if (property == kNodeGuide) {
    const auto* object = document.object_of(id);
    return object ? std::optional<AnimationValue>{AnimationValue{object->guide}} : std::nullopt;
  }
  // DATA-002a: a Data Source Field's source and column title are structural text.
  if (property == kFieldDataSourceSource || property == kFieldDataSourceColumn) {
    const auto* field = document.find_field(id);
    if (!field) return std::nullopt;
    return AnimationValue{property == kFieldDataSourceSource ? field->data_source.source.text()
                                                             : field->data_source.column.title};
  }
  return animation_base_value(document, id, property);
}

using Nodes = std::unordered_map<std::string_view, Uuid>;
Nodes node_index(const Document& document) {
  // Resolve against existing nodes so untrusted text is never interned.
  Nodes nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  for(const auto& item:document.surface_materials.all().items)nodes.emplace(item.id.text(),item.id);
  return nodes;
}

std::vector<Uuid> resolve(const Nodes& nodes, std::span<const std::string> targets,
                          std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { refused.push_back({text, {}, "duplicate"}); continue; }
    ids.push_back(found->second);
  }
  return ids;
}

const AnimationTrack* track_of(const Document& document, const Uuid& owner, std::string_view property) {
  return document.find_container_animation_track(owner, property);
}

bool transform_position(std::string_view id) { return id == kTransformPositionX || id == kTransformPositionY; }

std::optional<double> default_number(std::string_view id) {
  if(id.starts_with("surface_material_tag.") && id.find(".mapping.")!=std::string_view::npos) {
    if(id.ends_with(".scale_u") || id.ends_with(".scale_v"))return 1.;
    if(id.ends_with(".uv") || id.ends_with(".wrap_u") || id.ends_with(".wrap_v"))return -1.;
    if(id.ends_with(".offset_u") || id.ends_with(".offset_v") || id.ends_with(".rotation"))return 0.;
  }
  static const TransformIntent defaults;
  if (id.starts_with("transform.")) {
    if (const auto* value = transform_prefix_channel(defaults, id.substr(10))) return *value;
  }
  if (const auto value = transform_prefix_default(id)) return value;
  if (const auto* spec = spatial_number(id)) return spec->initial;
  return std::nullopt;
}

PropertyValue parametric_default(Parametric3DKind kind, std::string_view id) {
  if (id == kParametric3DEdges) return std::string("fillet");
  for (const auto& choice : parametric_3d_choices())
    if (choice.id == id) return std::string(choice.options.front().value);
  const auto defaults = default_parametric_3d(kind);
  for (const auto& number : parametric_3d_numbers())
    if (number.id == id) return defaults.*number.member;
  return 0.; // Only registered, applicable primitive addresses reach this helper.
}

// The value type the catalog promises for each property type; enums are integral numbers.
bool value_matches(const PropertyDefinition& definition, const PropertyValue& value) {
  switch (definition.type) {
    // A numeric property with listed choices (e.g. Barcode Symbology) also accepts a choice token.
    case PropertyType::number:
      if (const auto* token = std::get_if<std::string>(&value))
        return std::ranges::any_of(definition.options, [&](const auto& choice) { return choice.value == *token; });
      return std::holds_alternative<double>(value);
    case PropertyType::boolean: return std::holds_alternative<bool>(value);
    case PropertyType::color: return std::holds_alternative<Color>(value);
    // Integer-backed choices and source indices (e.g. glTF scene/clip/camera/display) are catalogued as strings;
    // a number is checked against the authored base per target (integer_backed below).
    case PropertyType::string: return std::holds_alternative<std::string>(value) || std::holds_alternative<double>(value);
    default: return false;
  }
}

bool integer_backed(const std::optional<AnimationValue>& base) {
  return base && std::holds_alternative<std::int64_t>(*base);
}

// A string for an integer-backed property: a choice token or label, or decimal integer text (API-035).
std::optional<std::int64_t> integer_choice(const PropertyDefinition& definition, const std::string& text) {
  for (const auto& choice : definition.options)
    if (choice.value == text || choice.label == text) return choice.index;
  std::int64_t value{};
  const auto* end = text.data() + text.size();
  const auto [last, error] = std::from_chars(text.data(), end, value);
  if (error != std::errc{} || last != end || text.empty()) return std::nullopt;
  if (value < definition.minimum || value > definition.maximum) return std::nullopt;
  if (!definition.options.empty() && std::ranges::none_of(definition.options, [&](const PropertyChoice& choice) {
        return choice.index == value;
      })) return std::nullopt;
  return value;
}

std::optional<double> number_of(const std::optional<AnimationValue>& value) {
  if (!value) return std::nullopt;
  if (const auto* n = std::get_if<double>(&*value)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&*value)) return static_cast<double>(*i);
  return std::nullopt;
}

bool in_range(const PropertyDefinition& definition, double value) {
  if (!std::isfinite(value) || value < definition.minimum || value > definition.maximum) return false;
  if (definition.options.empty()) return true;
  return std::ranges::any_of(definition.options, [&](const PropertyChoice& choice) {
    return static_cast<double>(choice.index) == value;
  });
}

AnimationValue animation_value(const PropertyValue& value, const std::optional<AnimationValue>& like) {
  if (const auto* n = std::get_if<double>(&value)) {
    if (like && std::holds_alternative<std::int64_t>(*like)) return static_cast<std::int64_t>(std::llround(*n));
    return *n;
  }
  if (const auto* b = std::get_if<bool>(&value)) return *b;
  if (const auto* c = std::get_if<Color>(&value)) return *c;
  return std::get<std::string>(value);
}

// One edit as applied to one owner: absolute and reset values, or add/multiply on `current`.
std::optional<double> resolved_number(const AutomationPropertyEdit& edit, double requested, std::optional<double> current) {
  if (edit.reset || edit.mode == PropertyEditMode::absolute) return requested;
  if (!current) return std::nullopt;
  return edit.mode == PropertyEditMode::add ? *current + requested : *current * requested;
}
}  // namespace

std::optional<LifecycleRefusal> AutomationCommands::edit_precondition(const AutomationState& expected) const {
  if (!editor_.session_.document_open) return LifecycleRefusal{"document_closed", "No document is open"};
  if (busy()) return LifecycleRefusal{"busy", "Finish the active edit, audition or transaction first"};
  if (state() != expected)
    return LifecycleRefusal{"stale_context", "The document, history, selection or editing context changed"};
  return std::nullopt;
}

PropertyDescribeResult AutomationCommands::describe_properties(std::span<const std::string> targets,
                                                               std::span<const std::string> properties,
                                                               std::string_view prefix, std::optional<double> at,
                                                               TransformSpace space) const {
  PropertyDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kPropertyTargets || properties.size() > kPropertyNames) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe 1 to 64 targets and at most 64 named properties"};
    return result;
  }
  if (at && (!std::isfinite(*at) || std::abs(*at) > 1.0e7)) {
    result.refusal = LifecycleRefusal{"invalid_request", "The sampled frame must be finite"};
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), targets, result.refused);
  std::vector<std::pair<const PropertyDefinition*, std::string_view>> definitions;
  for (const auto& name : properties) {
    const auto* definition = find_property_definition(name);
    if (!definition) result.refused.push_back({{}, name, "unknown_property"});
    else if (std::ranges::none_of(definitions, [&](const auto& item) { return item.second == name; })) definitions.emplace_back(definition, name);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets or properties; nothing was described"};
    return result;
  }
  const bool named = !definitions.empty();
  if (!named)
    for (const auto& definition : property_definitions())
      if (definition.id.starts_with(prefix) && definition.id != "packing.scale_field" && definition.id != "packing.mask_field")
        definitions.emplace_back(&definition, definition.id);
  // Another frame samples the authored tracks there (the timeline's frame sampling) on a disposable snapshot; the
  // playhead frame stays the evaluated document, so `sampled` there matches the unframed describe.
  std::optional<FrameDocument> sampled_frame;
  if (at && *at != static_cast<double>(editor_.timeline_.current_frame))
    sampled_frame.emplace(sampled_document_at_frame(document, *at, document.mutation_revision(), {}));
  const Document& frame = sampled_frame ? sampled_frame->document() : editor_.session.evaluated_document();
  const auto world_value = [&](const Uuid& id, std::string_view property,
                               const std::optional<AnimationValue>& sampled) -> std::optional<AnimationValue> {
    if (space != TransformSpace::world) return std::nullopt;
    if (property == kTransformPositionX || property == kTransformPositionY) {
      const auto matrix = transform_input_world_matrix(frame, id);
      const auto x = number_of(animation_base_value(frame, id, kTransformPositionX));
      const auto y = number_of(animation_base_value(frame, id, kTransformPositionY));
      if (!matrix || !x || !y || !sampled) return std::nullopt;
      const auto world = transform_point(*matrix, {*x, *y});
      return AnimationValue{property == kTransformPositionX ? world.x : world.y};
    }
    if (property != kTransformRotation && property != kTransformScaleX && property != kTransformScaleY) return std::nullopt;
    const auto world = frame.world_transform(id);
    if (!world) return std::nullopt;
    return AnimationValue{property == kTransformRotation ? world->rotation
                          : property == kTransformScaleX ? world->scale.x : world->scale.y};
  };
  for (const auto& [definition, address] : definitions) {
    const auto eligible = editor_.eligible_targets(address, ids, &frame);
    PropertyDescription description{definition, std::string(definition->label), eligible.size(), 0, false, false, false, std::nullopt, {}, std::string(address)};
    description.partial = partial_selection_property(address);
    // Unnamed listings follow the inspector: shared properties, or partial-selection families.
    if (!named && (eligible.empty() || (!description.partial && eligible.size() != ids.size()))) continue;
    if (result.properties.size() == kPropertyDescriptions) { result.truncated = true; break; }
    std::optional<AnimationValue> first;
    for (const auto& id : ids) {
      const bool applicable = std::ranges::find(eligible, id) != eligible.end();
      const auto* track = applicable ? track_of(document, id, address) : nullptr;
      PropertyTargetState target{id, applicable, track != nullptr, !track || track->enabled, std::nullopt, std::nullopt, std::nullopt};
      if (applicable) {
        description.animatable |= animatable_property_type(document, id, address).has_value();
        description.keyed += track ? 1U : 0U;
        target.sampled = animation_base_value(frame, id, address);
        if (named) target.base = animation_base_value(document, id, address);
        // API-043: a Selection Object's rules are structural text the inspector reads from the object itself.
        if (const auto* rules = address.starts_with("selection.") ? selection_object(document, id) : nullptr) {
          target.sampled = AnimationValue{address == "selection.include" ? rules->include : rules->exclude};
          if (named) target.base = target.sampled;
        }
        // The Halftone Shape Set is a structural list, reported as comma-separated IDs.
        if (const auto* generator = address == kHalftoneShapesProperty ? document.find_generate_modifier(id) : nullptr) {
          target.sampled = AnimationValue{halftone_shape_list_text(generator->halftone.shapes)};
          if (named) target.base = target.sampled;
        }
        // GAME-034: the Guide role is a static flag on the object, not an authored channel.
        if (const auto* object = address == kNodeGuide ? document.object_of(id) : nullptr) {
          target.sampled = AnimationValue{object->guide};
          if (named) target.base = target.sampled;
        }
        if (address == kFieldDataSourceSource || address == kFieldDataSourceColumn) {
          target.sampled = stored_value(document, id, address);
          if (named) target.base = target.sampled;
        }
        if (named) target.world = world_value(id, address, target.sampled);
        if (!first) first = target.sampled;
        else if (target.sampled != first) description.mixed = true;
      }
      if (named) description.targets.push_back(std::move(target));
    }
    if (!description.mixed) description.common = first;
    result.properties.push_back(std::move(description));
  }
  return result;
}

PropertyEditReceipt AutomationCommands::edit_properties(const AutomationState& expected,
                                                        const PropertyEditRequest& request) {
  auto& session = editor_.session_;
  PropertyEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    if (receipt.refusal) receipt.results.clear();
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kPropertyTargets || request.edits.empty() ||
      request.edits.size() > kPropertyEdits)
    return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 64 targets with 1 to 16 property edits"});
  if (request.frame && !std::isfinite(*request.frame))
    return finish(LifecycleRefusal{"invalid_request", "The key frame must be finite"});
  const auto& document = session.document;
  const auto& frame_document = editor_.session.evaluated_document();
  const auto ids = resolve(node_index(document), request.targets, receipt.refused);
  const double key_frame = request.frame.value_or(static_cast<double>(editor_.timeline_.current_frame));

  // Validate everything before any mutation; a refused (target, property) refuses the call.
  struct Planned final { Uuid owner; std::size_t edit{}; AnimationValue value; };
  std::vector<Planned> planned;
  std::vector<std::vector<Uuid>> edit_targets(request.edits.size());
  for (std::size_t index = 0; index < request.edits.size(); ++index) {
    const auto& edit = request.edits[index];
    const auto refuse = [&](std::string target, std::string code) { receipt.refused.push_back({std::move(target), edit.property, std::move(code)}); };
    const auto* definition = find_property_definition(edit.property);
    // Material tags have identity-bearing addresses, not static inspector rows.
    // Bind the authored address before admitting it; eligibility below still
    // requires that this exact tag belongs to each requested owner.
    std::optional<PropertyDefinition> tag_definition;
    if (!definition) {
      const auto binding = bind_authored_property(edit.property);
      if (binding && binding.property->id == "surface_material_tag.*.enabled") {
        tag_definition.emplace(PropertyDefinition{.id = edit.property, .label = "Enabled", .type = PropertyType::boolean});
        definition = &*tag_definition;
      }
    }
    if (!definition) { refuse({}, "unknown_property"); continue; }
    if (std::ranges::count(request.edits, edit.property, &AutomationPropertyEdit::property) > 1) { refuse({}, "duplicate_property"); continue; }
    if (request.space == TransformSpace::world && !transform_position(edit.property)) { refuse({}, "unsupported_space"); continue; }
    if (request.space == TransformSpace::world && (edit.mode == PropertyEditMode::multiply ||
        edit.mode != request.edits.front().mode || request.edits.size() != 2)) { refuse({}, "invalid_request"); continue; }
    PropertyValue requested = edit.value;
    const bool reset_parametric = edit.reset && edit.property.starts_with(kParametric3DPrefix);
    if (reset_parametric) requested = parametric_default(Parametric3DKind::box, edit.property);
    else if (edit.reset) {
      const auto value = default_number(edit.property);
      if (!value) { refuse({}, "no_default"); continue; }
      requested = *value;
    } else if (!value_matches(*definition, requested)) { refuse({}, "invalid_type"); continue; }
    const bool numeric = std::holds_alternative<double>(requested);
    if (edit.mode != PropertyEditMode::absolute && (!numeric || !definition->options.empty())) { refuse({}, "invalid_mode"); continue; }
    if (const auto* color = std::get_if<Color>(&requested); color && color->space != ColorSpace::srgb) { refuse({}, "unsupported_value"); continue; }
    if (numeric && edit.mode == PropertyEditMode::absolute && request.space == TransformSpace::local &&
        !in_range(*definition, std::get<double>(requested))) { refuse({}, "out_of_range"); continue; }
    const auto eligible = editor_.eligible_targets(edit.property, ids);
    // A 3D primitive takes its look from a Material tag (material_link), not solid.material.*.
    const auto material_tagged = [&](const Uuid& id) {
      return edit.property.starts_with("solid.material.") && surface_material_object(document, id);
    };
    if (eligible.empty() && !ids.empty()) {
      refuse({}, std::ranges::all_of(ids, material_tagged) ? "uses_material_tag" : "not_applicable");
      continue;
    }
    for (const auto& id : ids) {
      if (std::ranges::find(eligible, id) == eligible.end()) {
        if (request.inapplicable == InapplicableTargets::skip && partial_selection_property(edit.property))
          receipt.results.push_back({id, edit.property, AutomationChange::unchanged, true, std::nullopt, std::nullopt, std::nullopt});
        else refuse(std::string(id.text()), material_tagged(id) ? "uses_material_tag" : "not_applicable");
        continue;
      }
      if (document.effective_lock(id, LockScope::full_branch)) { refuse(std::string(id.text()), "locked"); continue; }
      if (reset_parametric)
        requested = parametric_default(document.find_primitive(id)->parametric_3d.kind, edit.property);
      edit_targets[index].push_back(id);
      // Relative and keyed values resolve against what the owner shows at the edited frame.
      const auto* track = track_of(document, id, edit.property);
      if (request.frame && !animatable_property_type(document, id, edit.property)) { refuse(std::string(id.text()), "not_animatable"); continue; }
      if (request.frame && track && !track->enabled) { refuse(std::string(id.text()), "track_disabled"); continue; }
      const auto base = animation_base_value(document, id, edit.property);
      const auto current = !request.frame ? animation_base_value(frame_document, id, edit.property)
          : track ? sample_track(*track, *request.frame, animation_sampling_rules(edit.property)) : base;
      if (definition->type == PropertyType::string && integer_backed(base) && !numeric) {
        const auto chosen = integer_choice(*definition, std::get<std::string>(requested));
        if (!chosen) { refuse(std::string(id.text()), "invalid_value"); continue; }
        planned.push_back({id, index, *chosen});
        continue;
      }
      if (definition->type == PropertyType::string && numeric != integer_backed(base)) {
        refuse(std::string(id.text()), "invalid_type");
        continue;
      }
      if (!numeric) { planned.push_back({id, index, animation_value(requested, base)}); continue; }
      auto value = resolved_number(edit, std::get<double>(requested), number_of(current));
      if (value && request.space == TransformSpace::world) {
        // World values map through the space the position channels live in.
        const auto matrix = transform_input_world_matrix(frame_document, id);
        const auto inverted = matrix ? inverse(*matrix) : std::nullopt;
        if (!inverted) { refuse(std::string(id.text()), "not_invertible"); continue; }
        planned.push_back({id, index, *value});
        continue;  // Resolved jointly with the companion axis below.
      }
      if (!value || !in_range(*definition, *value)) { refuse(std::string(id.text()), "out_of_range"); continue; }
      planned.push_back({id, index, animation_value(*value, base)});
    }
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets or properties were refused; nothing changed"});

  if (request.space == TransformSpace::world) {
    // A world point (or delta) needs both axes: missing axes keep the current world value (or 0 delta).
    const auto find = [&](const Uuid& owner, std::string_view property) {
      return std::ranges::find_if(planned, [&](const Planned& p) { return p.owner == owner && request.edits[p.edit].property == property; });
    };
    for (const auto& id : ids) {
      const auto matrix = *transform_input_world_matrix(frame_document, id);
      const auto inverted = *inverse(matrix);
      const auto x = find(id, kTransformPositionX), y = find(id, kTransformPositionY);
      const bool relative = request.edits.front().mode == PropertyEditMode::add;
      const auto local = [&](std::string_view property) {
        const auto* track = track_of(document, id, property);
        return number_of(!request.frame ? animation_base_value(frame_document, id, property)
            : track ? sample_track(*track, *request.frame) : animation_base_value(document, id, property)).value_or(0.0);
      };
      const Point current_local{local(kTransformPositionX), local(kTransformPositionY)};
      const auto current_world = transform_point(matrix, current_local);
      Point next_local;
      if (relative) {
        const Point delta{x != planned.end() ? std::get<double>(request.edits[x->edit].value) : 0.0,
                          y != planned.end() ? std::get<double>(request.edits[y->edit].value) : 0.0};
        const auto origin = transform_point(inverted, {}), end = transform_point(inverted, delta);
        next_local = {current_local.x + end.x - origin.x, current_local.y + end.y - origin.y};
      } else {
        const Point world{x != planned.end() ? std::get<double>(request.edits[x->edit].value) : current_world.x,
                          y != planned.end() ? std::get<double>(request.edits[y->edit].value) : current_world.y};
        next_local = transform_point(inverted, world);
      }
      for (auto& p : planned) {
        if (p.owner != id) continue;
        p.value = request.edits[p.edit].property == kTransformPositionX ? next_local.x : next_local.y;
        if (!in_range(*find_property_definition(request.edits[p.edit].property), std::get<double>(p.value)))
          return finish(LifecycleRefusal{"refused_targets", "A world position maps outside the local range; nothing changed"});
      }
    }
  }

  std::vector<std::pair<std::optional<AnimationValue>, std::optional<AnimationTrack>>> before_values;
  for (const auto& p : planned) {
    const auto& property = request.edits[p.edit].property;
    const auto* track = track_of(document, p.owner, property);
    before_values.emplace_back(stored_value(document, p.owner, property),  // GAME-034: Guide
                               track ? std::optional{*track} : std::nullopt);
  }
  const auto history = session.history_revision;
  receipt.label = request.frame ? "Key Properties" : request.edits.size() == 1 && request.edits.front().reset ? "Reset to Default" : "Set Properties";
  ActionResult result{true, {}};
  if (request.frame) {
    // Explicit-frame keys never move the playhead and never touch base intent.
    const auto before = editor_.snapshot();
    auto candidate = document;
    for (const auto& p : planned) {
      if (auto refusal = selected_layer_edit_refusal(candidate, p.owner, request.edits[p.edit].property, *request.frame); !refusal.empty())
        return finish(LifecycleRefusal{"refused_targets", std::move(refusal)});
      if (!candidate.upsert_animation_key(p.owner, request.edits[p.edit].property, *request.frame, p.value, request.interpolation)) {
        return finish(LifecycleRefusal{"operation_failed", "Key value was refused: " + request.edits[p.edit].property});
      }
    }
    session.document = std::move(candidate);
    editor_.evaluate();
    editor_.push_history(receipt.label, before);
  } else {
    // Group owners that share identical resolved edits; uniform requests are one group and
    // take the inspector's own command (including its shared color and Auto Key paths).
    const bool uniform = request.space == TransformSpace::local &&
        std::ranges::none_of(request.edits, [](const auto& edit) {
          return edit.reset && edit.property.starts_with(kParametric3DPrefix);
        });
    std::vector<std::pair<std::vector<Uuid>, std::vector<PropertyEdit>>> groups;
    if (uniform) {
      std::vector<PropertyEdit> edits;
      for (const auto& edit : request.edits)
        edits.push_back({edit.property, edit.reset ? PropertyValue{*default_number(edit.property)} : edit.value,
                         edit.reset ? PropertyEditMode::absolute : edit.mode});
      std::vector<Uuid> targets;
      for (const auto& list : edit_targets)
        for (const auto& id : list) if (std::ranges::find(targets, id) == targets.end()) targets.push_back(id);
      result = editor_.properties.set_target_properties(edits, targets, receipt.label);
    } else {
      for (const auto& id : ids) {
        std::vector<PropertyEdit> edits;
        for (const auto& p : planned) {
          if (p.owner != id) continue;
          const auto value = std::visit([](const auto& typed) -> PropertyValue {
            if constexpr (std::is_same_v<std::decay_t<decltype(typed)>, std::int64_t>) return double(typed);
            else return typed;
          }, p.value);
          edits.push_back({request.edits[p.edit].property, value});
        }
        const auto same = std::ranges::find_if(groups, [&](const auto& group) { return group.second.size() == edits.size() &&
            std::ranges::equal(group.second, edits, [](const PropertyEdit& a, const PropertyEdit& b) { return a.id == b.id && a.value == b.value; }); });
        if (same != groups.end()) same->first.push_back(id); else groups.push_back({{id}, std::move(edits)});
      }
      if (groups.size() == 1) result = editor_.properties.set_target_properties(groups.front().second, groups.front().first, receipt.label);
      else {
        editor_.evaluation_.set_quality(EvaluationQuality::preview);
        const auto before = editor_.snapshot();
        for (const auto& group : groups)
          if (result = apply_unsolved_edits(editor_, group.second, group.first); !result.ok) { editor_.restore(before); break; }
        if (result.ok) editor_.push_history(receipt.label, before);
      }
    }
  }
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  for (std::size_t index = 0; index < planned.size(); ++index) {
    const auto& p = planned[index];
    const auto& property = request.edits[p.edit].property;
    const auto& [base_before, track_before] = before_values[index];
    PropertyEditResult item{p.owner, property, AutomationChange::applied, false, base_before,
                            stored_value(session.document, p.owner, property), std::nullopt};
    const auto* track = track_of(session.document, p.owner, property);
    if (track) {
      const auto key = std::ranges::find_if(track->keys, [&](const AnimationKey& k) { return std::abs(k.frame - key_frame) < 1e-9; });
      if (key != track->keys.end()) item.key = TrackKeyRef{track->id, key->id};
    }
    const bool track_same = track_before.has_value() == (track != nullptr) && (!track || *track_before == *track);
    if (track_same && item.base_before == item.base_after) item.change = AutomationChange::unchanged;
    receipt.results.push_back(std::move(item));
  }
  return finish();
}

}  // namespace vecto::core
