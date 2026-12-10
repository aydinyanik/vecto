#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/path_point_graph.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_graph_pose.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// "shadow_offset_x" -> "Shadow Offset X"; "offset.rotation" -> "Offset Rotation".
std::string title(std::string_view id) {
  std::string result(id);
  bool capital = true;
  for (auto& c : result) {
    if (c == '_' || c == '.') { c = ' '; capital = true; }
    else if (capital) { c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); capital = false; }
  }
  return result;
}

// Descriptors supply fields, types and ranges, including separately registered
// FX families. Only the candidate patterns are cached: component identities and
// owner/type-dependent eligibility come from the current document instance.
const std::vector<const AuthoredProperty*>& effect_fields() {
  static const auto fields = [] {
    std::vector<const AuthoredProperty*> result;
    for (const auto* property : authored_property_descriptors())
      if (property->id.starts_with("effect.*.")) result.push_back(property);
    return result;
  }();
  return fields;
}

void append_effect_fields(const Document& doc, const Uuid& definition, const EffectEntry& effect,
                          const std::string& group, std::vector<GraphTagProperty>& out) {
  constexpr std::string_view prefix = "effect.*.";
  constexpr std::string_view lights = "spectral_refraction.light.*.";
  const auto type = std::string(effect_type_name(effect.type));
  const auto append = [&](const AuthoredProperty& property, const Uuid& component,
                          std::string field, std::string label) {
    const PropertyBinding binding{&property, {effect.id, component}};
    if (!property.read || !property.write || !bound_value(binding, doc, definition)) return;
    const auto value_type = property.type_of ? property.type_of(binding, doc, definition) : std::optional{property.type};
    if (!value_type || *value_type == AnimationValueType::reference || *value_type == AnimationValueType::optional_reference) return;
    out.push_back({effect_animation_property(effect.id, field), std::move(label), group, property.minimum, property.maximum,
                   *value_type});
  };
  for (const auto* property : effect_fields()) {
    const auto field = property->id.substr(prefix.size());
    if (field.starts_with(lights) && effect.type == EffectType::spectral_refraction) {
      const auto member = field.substr(lights.size());
      for (std::size_t i = 0; i < effect.spectral_refraction.lights.size(); ++i) {
        const auto& light = effect.spectral_refraction.lights[i];
        const auto label = "Light " + std::to_string(i + 1) +
            (member == "x" || member == "y" ? " Position " : " · ") + title(member);
        append(*property, light.id, spectral_light_field(light.id, member), label);
      }
    } else if (field.find_first_of("*#$%@") == std::string_view::npos) {
      auto label = field;
      if (label.starts_with(type + "_") || label.starts_with(type + ".")) label.remove_prefix(type.size() + 1);
      if (label.starts_with("levels.")) label.remove_prefix(7);
      append(*property, {}, std::string(field), title(label));
    }
  }
}

std::string constraint_label(const Document& doc, const ConstraintTag& tag, std::string_view member) {
  for (const auto& pose : tag.poses.poses)
    if (member == "pose." + pose.id.text() + "." + std::string(kRigPoseWeight)) return pose.name + " · Weight";
  const auto target_prefix = std::string_view("target.");
  if (member.starts_with(target_prefix)) {
    for (const auto& target : tag.targets) {
      const auto prefix = std::string(target_prefix) + target.object.text() + ".";
      if (!member.starts_with(prefix)) continue;
      const auto* object = doc.object_of(target.object);
      return (object ? object->name : std::string("Target")) + " · " + title(member.substr(prefix.size()));
    }
  }
  for (const auto& spec : kConstraintTagNumbers) if (spec.id == member) return std::string(spec.label);
  for (const auto& spec : kConstraintTagBooleans) if (spec.id == member) return std::string(spec.label);
  for (const auto& spec : kIkChainNumbers) if (spec.id == member) return std::string(spec.label);
  for (const auto& spec : kIkChainBooleans) if (spec.id == member) return std::string(spec.label);
  return title(member);
}

void constraint_range(std::string_view member, GraphTagProperty& property) {
  if (member == kConstraintStrength || member.starts_with("pose.")) { property.minimum = 0; property.maximum = 1; }
  else if (member.ends_with(kConstraintWeight)) { property.minimum = 0; property.maximum = kConstraintMaxWeight; }
  for (const auto& spec : kConstraintTagNumbers)
    if (spec.id == member) { property.minimum = spec.minimum; property.maximum = spec.maximum; }
  for (const auto& spec : kIkChainNumbers)
    if (spec.id == member) { property.minimum = spec.minimum; property.maximum = spec.maximum; }
}

constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kPhysicsTagFlags{{
    {"physics.enabled", "Enabled"}, {"physics.mode", "Mode"}, {"physics.collision_shape", "Collision Shape"},
    {"physics.fixed_rotation", "Fixed Rotation"}, {"physics.allow_sleep", "Allow Sleep"}, {"physics.bullet", "Bullet"}}};
constexpr std::string_view kPhysicsScope = "physics";

// Repeated FX keep distinct node names: "Gaussian Blur", "Gaussian Blur 2".
template<class Visit> void visit_effects(const Document& doc, const Uuid& owner, Visit&& visit) {
  const auto* appearance = doc.appearance.appearance_of(owner);
  if (!appearance) return;
  std::vector<std::string> names;
  for (const auto& id : appearance->style_tags) {
    const auto* tag = doc.appearance.find_style_tag(id);
    const auto* definition = tag ? doc.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    for (const auto& effect : definition->effects) {
      if (effect.type == EffectType::unknown) continue;
      auto name = effect.type == EffectType::group ? effect.group_name : std::string(effect_type_display_name(effect.type));
      const auto same = std::ranges::count(names, name);
      names.push_back(name);
      if (same) name += " " + std::to_string(same + 1);
      visit(*tag, effect, std::move(name));
    }
  }
}

std::string constraint_scope(const ConstraintTag& tag) { return std::string(kConstraintTagPrefix) + tag.id.text() + "."; }
std::string constraint_name(const ConstraintTag& tag) {
  return tag.name.empty() ? std::string(object_constraint_kind_label(tag.kind)) : tag.name;
}
}  // namespace

std::vector<GraphTagProperty> graph_tag_properties(const Document& doc, const Uuid& owner) {
  std::vector<GraphTagProperty> result;
  visit_effects(doc, owner, [&](const StyleTagIntent& tag, const EffectEntry& effect, const std::string& group) {
    append_effect_fields(doc, tag.definition, effect, group, result);
  });
  if (const auto* stack = doc.object_constraints.find(owner))
    for (const auto& tag : stack->tags) {
      const auto group = constraint_name(tag);
      const auto prefix = constraint_scope(tag);
      for (auto& address : constraint_tag_addresses(tag)) {
        const auto member = std::string_view(address).substr(prefix.size());
        GraphTagProperty property{{}, constraint_label(doc, tag, member), group};
        constraint_range(member, property);
        property.id = std::move(address);
        result.push_back(std::move(property));
      }
    }
  if (doc.physics.rigid_body(owner)) {
    for (const auto& number : kPhysicsNumbers)
      result.push_back({std::string(number.id), std::string(number.label), "Physics", number.minimum, number.maximum});
    for (const auto& [id, label] : kPhysicsTagFlags) result.push_back({std::string(id), std::string(label), "Physics"});
    if (!particle_physics_owner(doc, owner)) {
      result.push_back({std::string(kFractureEnabled), "Breakable", "Physics"});
      result.push_back({std::string(kFracturePattern), "Break Pattern", "Physics"});
      for (const auto& number : kFractureNumbers)
        result.push_back({std::string(number.id), std::string(number.label), "Physics", number.minimum, number.maximum});
    }
  }
  return result;
}

std::vector<GraphTagProperty> graph_effect_properties(const Document& doc, const Uuid& definition,
                                                     const EffectEntry& effect) {
  std::vector<GraphTagProperty> result;
  append_effect_fields(doc, definition, effect, std::string(effect_type_display_name(effect.type)), result);
  return result;
}

std::vector<GraphTagScope> graph_tag_scopes(const Document& doc, const Uuid& owner) {
  std::vector<GraphTagScope> result;
  visit_effects(doc, owner, [&](const StyleTagIntent& tag, const EffectEntry& effect, std::string name) {
    result.push_back({tag.id, effect_animation_property(effect.id, ""), std::move(name)});
  });
  if (const auto* stack = doc.object_constraints.find(owner))
    for (const auto& tag : stack->tags) result.push_back({tag.id, constraint_scope(tag), constraint_name(tag)});
  if (doc.physics.rigid_body(owner)) result.push_back({owner, std::string(kPhysicsScope), "Physics"});
  return result;
}

std::vector<PropertyGraphNode> graph_tag_nodes(const Document& doc, const Uuid& tag, Point position, const Uuid& owner_hint) {
  // A Tracks list row (a Motion Tracker's track) adds a Track Sample for that track.
  if (auto sample = graph_track_sample_node(doc, tag, position)) return {std::move(*sample)};
  std::optional<Uuid> owner;
  if (!owner_hint.empty()) owner = owner_hint;
  else if (const auto* style = doc.appearance.find_style_tag(tag)) owner = style->owner;
  else if (const auto constrained = doc.object_constraints.owner_of_tag(tag)) owner = constrained;
  else if (doc.physics.rigid_body(tag)) owner = tag;
  const auto* object = owner ? doc.object_of(*owner) : nullptr;
  if (!object) return {};
  const auto effect = effect_animation_property(tag, "");
  std::vector<PropertyGraphNode> result;
  for (auto& scope : graph_tag_scopes(doc, *owner)) {
    if (scope.tag != tag && scope.scope != effect) continue;
    PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = PropertyGraphNodeKind::read_animated;
    node.position = {position.x, position.y + 160.0 * static_cast<double>(result.size())};
    node.reference = {true, *owner, {}};
    node.name = object->name + " · " + scope.label;
    node.scope = std::move(scope.scope);
    result.push_back(std::move(node));
  }
  return result;
}

std::string graph_property_scope(std::string_view property) {
  if (property.starts_with(kPathPointGraphScope)) return std::string(kPathPointGraphScope);
  for (const auto prefix : {std::string_view("effect."), kConstraintTagPrefix})
    if (property.starts_with(prefix))
      if (const auto dot = property.find('.', prefix.size()); dot != std::string_view::npos)
        return std::string(property.substr(0, dot + 1));
  const auto rigid = [&](std::string_view id) { return property == id; };
  if (std::ranges::any_of(kPhysicsNumbers, rigid, &PhysicsNumber::id) ||
      std::ranges::any_of(kPhysicsTagFlags, rigid, [](const auto& flag) { return flag.first; }) ||
      fracture_property(property))
    return std::string(kPhysicsScope);
  return {};
}

std::vector<GraphWriteProperty> graph_node_properties(const Document& doc, const Uuid& target, const PropertyGraphNode& node) {
  auto result = node.kind == PropertyGraphNodeKind::write_property ? graph_properties(doc, target) : graph_read_properties(doc, target);
  // A Vec2D socket's scope is its X channel's. At Time samples property animation,
  // not evaluated Geometry or Field resources, so it offers none (CORE-080).
  std::erase_if(result, [&](const auto& spec) {
    return graph_property_scope(graph_property_first(spec)) != node.scope ||
        (graph_pose_socket(spec.id) && node.kind != PropertyGraphNodeKind::read_result) ||
        (node.kind == PropertyGraphNodeKind::read_at_time && spec.resource != GraphResourceType{});
  });
  return result;
}

Uuid graph_property_owner(const Document& doc, const Uuid& owner, std::string_view property) {
  if (!property.starts_with("effect.")) return owner;
  const auto* appearance = doc.appearance.appearance_of(owner);
  if (!appearance) return owner;
  const auto tail = property.substr(7);
  for (const auto& id : appearance->style_tags) {
    const auto* tag = doc.appearance.find_style_tag(id);
    const auto* definition = tag ? doc.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    for (const auto& effect : definition->effects) {
      const auto text = effect.id.text();
      if (tail.size() > text.size() && tail.starts_with(text) && tail[text.size()] == '.') return definition->id;
    }
  }
  return owner;
}

std::optional<AnimationPropertyAddress> graph_host_address(const Document& doc, const AnimationPropertyAddress& address,
                                                           std::span<const Uuid> preferred) {
  if (doc.object_of(address.owner)) return address;
  if (!address.property.starts_with("effect.") || !doc.appearance.find_style_definition(address.owner)) return {};
  const auto owners = doc.appearance.style_owners(address.owner);
  const auto carries = [&](const Uuid& object) {
    return doc.object_of(object) && graph_property_owner(doc, object, address.property) == address.owner;
  };
  for (const auto& object : preferred)
    if (std::ranges::find(owners, object) != owners.end() && carries(object)) return AnimationPropertyAddress{object, address.property};
  for (const auto& object : owners)
    if (carries(object)) return AnimationPropertyAddress{object, address.property};
  return {};
}

}  // namespace vecto::core
