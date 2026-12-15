#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_pose.hpp"
#include "vecto/core/node_graph_clip_timing.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_graph_roll.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/path_point_graph.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "vecto/core/property_definitions.hpp"
#include <algorithm>
#include <cctype>
#include "vecto/core/physics_force.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/node_graph_landmark.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
std::vector<GraphWriteProperty> graph_query_outputs(PropertyGraphNodeKind kind) {
  if (kind == PropertyGraphNodeKind::sample_field)
    return {{"weight", "Weight", 0, 1, AnimationValueType::number, {}, "Field"}};
  if (kind == PropertyGraphNodeKind::clip_timing) return graph_clip_timing_outputs();
  if (kind == PropertyGraphNodeKind::roll_on_surface) return graph_roll_outputs();
  if (graph_is_track_sample(kind)) return graph_track_sample_outputs();
  if (graph_is_surface_sample(kind)) return graph_surface_sample_outputs();
  if (kind == PropertyGraphNodeKind::surface_stabilize) return graph_surface_stabilize_outputs();
  if (kind == PropertyGraphNodeKind::solved_camera_sample) return graph_solved_camera_outputs();
  if (graph_node_family(kind) == PropertyGraphNodeKind::landmark_sample) return graph_landmark_sample_outputs();
  return graph_is_raycast(kind) ? graph_raycast_outputs() : std::vector<GraphWriteProperty>{};
}
std::vector<GraphWriteProperty> graph_raycast_outputs() {
  using T = AnimationValueType;
  return {
      {"hit", "Hit", 0, 1, T::boolean, {}, "Hit"},
      {"position", "Position", -100000, 100000, T::number, "position.y", "Hit"},
      {"distance", "Distance", 0, 100000, T::number, {}, "Hit"},
      {"normal", "Normal", -1, 1, T::number, "normal.y", "Hit"},
      {"tangent", "Tangent", -1, 1, T::number, "tangent.y", "Hit"},
      {"hit_count", "Hit Count", 0, 1000000, T::integer, {}, "Hit"},
      {"curve_u", "Curve U", 0, 1, T::number, {}, "Surface"},
      {"contour", "Contour Index", -1, 1000000, T::integer, {}, "Surface"},
      {"object", "Object ID", 0, 0, T::text, {}, "Surface"},
      {"appearance_valid", "Appearance Sample Valid", 0, 1, T::boolean, {}, "Surface"},
      {"stroke_present", "Has Stroke", 0, 1, T::boolean, {}, "Stroke"},
      {"stroke_color", "Stroke Color", 0, 1, T::color, {}, "Stroke"},
      {"stroke_width", "Stroke Thickness", 0, 100000, T::number, {}, "Stroke"},
      {"stroke_width_world", "World Stroke Thickness", 0, 100000, T::number, {}, "Stroke"},
      {"fill_present", "Has Fill", 0, 1, T::boolean, {}, "Fill"},
      {"fill_color", "Fill Color", 0, 1, T::color, {}, "Fill"}};
}
namespace {
std::string group_for(std::string_view id) {
  if (id.starts_with("transform.")) return "Transform";
  if (id == kGraphTextContent) return "Text";
  if (id == kImageSource || id == kImageFit) return "Image";
  if (id.starts_with("text.")) return "Typography";
  if (id.starts_with("appearance.")) return "Appearance";
  if (id.starts_with("generate.output.")) return "Output Selections";
  if (id.starts_with("node.") || id == kGeometryOutput) return "Object";
  if (id.starts_with(kCustomPropertyPrefix)) return "Custom Properties";
  if (id == kPrimitiveWidth || id == kPrimitiveHeight || id == kPrimitiveRadius || id == kPrimitiveSize) return "Shape";
  std::string group(id.substr(0, id.find('.')));
  bool capital = true;
  for (auto& c : group) {
    if (c == '_') { c = ' '; capital = true; }
    else if (capital) { c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); capital = false; }
  }
  return group;
}
// The catalog in its documented order. `candidates` (all when null) filters ids before their
// type resolution, so a lookup builds only the entries it asks for, with identical contents.
std::vector<GraphWriteProperty> collect_graph_properties(const Document& doc, const Uuid& owner, const std::vector<std::string_view>* candidates) {
  std::vector<GraphWriteProperty> scalar;
  const auto add = [&](std::string_view id, std::string_view label) {
    if (candidates && std::ranges::find(*candidates, id) == candidates->end()) return;
    // Image Source is a link target without keys of its own (data-sources.md 6.4).
    const auto* image = id == kImageSource ? doc.raster.find_image(owner) : nullptr;
    const auto type = (id == kGraphTextContent && doc.find_text(owner)) || (image && image_source_target(*image))
        ? std::optional{AnimationValueType::text} : animatable_property_type(doc, graph_property_owner(doc, owner, id), id);
    // References/topology keep their existing explicit structural editors.
    if (!type || *type == AnimationValueType::reference || *type == AnimationValueType::optional_reference ||
        std::ranges::find(scalar, id, &GraphWriteProperty::id) != scalar.end()) return;
    GraphWriteProperty spec{std::string(id), std::string(label)};
    spec.type = *type; spec.group = group_for(id);
    if (id == kPrimitiveCornerRadius) spec.minimum = 0;
    scalar.push_back(std::move(spec));
  };
  // Transform and primary object fields precede the secondary groups.
  for (const auto& [id, label] : std::array<std::pair<std::string_view, std::string_view>, 7>{{
      {kTransformPositionX, "Position X"}, {kTransformPositionY, "Position Y"},
      {kTransformRotation, "Rotation"}, {kTransformScaleX, "Scale X"}, {kTransformScaleY, "Scale Y"},
      {kTransformOriginX, "Origin X"}, {kTransformOriginY, "Origin Y"}}}) add(id, label);
  add(kGraphTextContent, "Text Content");
  add(kImageSource, "Image Source");
  if (!candidates) for (const auto& spec : property_definitions()) add(spec.id, spec.label);
  else {
    // The static catalog's own index; definition order is address order in its span.
    std::vector<const PropertyDefinition*> found;
    for (const auto& id : *candidates) if (const auto* spec = find_property_definition(id)) found.push_back(spec);
    std::ranges::sort(found);
    for (const auto* spec : found) add(spec->id, spec->label);
  }
  // Force controls and UUID-addressed Field layers use the shared animation
  // bindings but are not entries in the static inspector catalog.
  if (const auto* force = doc.physics.find_physics_force(owner)) {
    add(kForceKind, "Force Kind");
    add(kForceAllBodies, "All Bodies");
    add(kForceLocalDirection, "Local Direction");
    add(kForceTurbulenceMode, "Turbulence Mode");
    for (const auto property : kForceProperties) add(property, group_for(property.substr(14)));
#define NOISE_FIELD(MEMBER, LOW, HIGH) add(std::string(kForceNoisePrefix) + #MEMBER, "Noise " + group_for(#MEMBER));
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
    for (const auto& target : force->targets) {
      const auto* object = doc.object_of(target.owner);
      const auto label = object ? object->name : target.owner.text();
      for (const auto member : {"application", "point_x", "point_y", "multiplier"})
        add(force_target_property(target.owner, member), label + " · " + group_for(member));
    }
  }
  if (const auto* layers = field_layers(doc, owner)) for (std::size_t i = 0; i < layers->size(); ++i) {
    const auto& layer = (*layers)[i];
    const auto label = layer.name.empty() ? "Field " + std::to_string(i + 1) : layer.name;
    const auto prefix = field_layer_property(layer.id, "");
    for (const auto& property : field_layer_properties(layer))
      add(property, label + " · " + group_for(std::string_view(property).substr(prefix.size())));
  }
  // Custom properties are UUID-addressed descriptors; numbers keep their own range.
  if (const auto* custom = doc.custom_properties.of(owner))
    for (const auto& property : custom->properties) {
      const auto id = custom_property_address(property);
      add(id, property.name);
      if (property.type == CustomPropertyType::number && !scalar.empty() && scalar.back().id == id) {
        scalar.back().minimum = custom_property_minimum(property);
        scalar.back().maximum = custom_property_maximum(property);
      }
    }
  // FX filter, constraint and physics tag parameters; tag property nodes list them by scope.
  for (const auto& property : graph_tag_properties(doc, owner)) {
    const auto before = scalar.size();
    add(property.id, property.label);
    if (scalar.size() == before) continue;
    scalar.back().group = property.group;
    scalar.back().minimum = property.minimum; scalar.back().maximum = property.maximum;
  }
  add(kNodeEnabled, "Enabled");
  add("appearance.base.fill.color.component.alpha", "Fill Opacity");
  // An X/Y number pair becomes one Vec2D socket named by their shared base, unless that
  // base is a property of its own: 3D Rotation X/Y must not take 2D Rotation's id.
  const auto pairs = [&](const std::string& x_id) {
    auto y = x_id; y.back() = 'y';
    const auto at = std::ranges::find(scalar, y, &GraphWriteProperty::id);
    const auto base = x_id.substr(0, x_id.size() - 2);
    return at != scalar.end() && at->type == AnimationValueType::number &&
        std::ranges::find(scalar, base, &GraphWriteProperty::id) == scalar.end();
  };
  std::vector<GraphWriteProperty> result;
  for (auto spec : scalar) {
    if (spec.type == AnimationValueType::number && (spec.id.ends_with(".y") || spec.id.ends_with("_y"))) {
      auto x = spec.id; x.back() = 'x';
      const auto at = std::ranges::find(scalar, x, &GraphWriteProperty::id);
      if (at != scalar.end() && at->type == AnimationValueType::number && pairs(x)) continue;
    }
    if (spec.type == AnimationValueType::number && (spec.id.ends_with(".x") || spec.id.ends_with("_x")) && pairs(spec.id)) {
      auto y = spec.id; y.back() = 'y';
      if (const auto at = std::ranges::find(scalar, y, &GraphWriteProperty::id); at != scalar.end()) {
        spec.second = y; spec.id.resize(spec.id.size() - 2);
        if (spec.label.ends_with(" X")) spec.label.resize(spec.label.size() - 2);
        else if (spec.label.starts_with("X ")) spec.label.erase(0, 2);
        spec.minimum = std::max(spec.minimum, at->minimum); spec.maximum = std::min(spec.maximum, at->maximum);
      }
    }
    result.push_back(std::move(spec));
  }
  // Path points (Follow Surface): UUID-addressed per anchor, already Vec2D pairs of their own scope.
  append_path_point_graph_properties(doc, owner, candidates, result);
  return result;
}
// Pairing reads only an id's x/y counterpart, so an entry (or a component of a pair) needs its
// own id, its pair base and their x/y components. The ids are spans of one buffer.
struct PropertyFamily final {
  std::string storage;
  std::vector<std::pair<std::size_t, std::size_t>> spans;  // offset and size in storage
  [[nodiscard]] std::vector<std::string_view> ids() const {
    std::vector<std::string_view> views;
    views.reserve(spans.size());
    for (const auto& [offset, length] : spans) views.push_back(std::string_view(storage).substr(offset, length));
    return views;
  }
};
PropertyFamily graph_property_family(std::span<const std::string> ids) {
  PropertyFamily family;
  auto& spans = family.spans;
  const auto add = [&](std::string_view stem, std::string_view suffix) {
    const auto size = stem.size() + suffix.size();
    for (const auto& [offset, length] : spans)
      if (length == size && std::string_view(family.storage).substr(offset, stem.size()) == stem &&
          std::string_view(family.storage).substr(offset + stem.size(), suffix.size()) == suffix) return;
    spans.emplace_back(family.storage.size(), size);
    family.storage.append(stem).append(suffix);
  };
  for (const std::string_view id : ids) {
    const bool component = id.size() > 2 && (id.ends_with(".x") || id.ends_with(".y") || id.ends_with("_x") || id.ends_with("_y"));
    for (const auto stem : {id, component ? id.substr(0, id.size() - 2) : id}) {
      add(stem, {});
      for (const std::string_view suffix : {".x", ".y", "_x", "_y"}) add(stem, suffix);
    }
  }
  return family;
}
}  // namespace
std::vector<GraphWriteProperty> graph_properties(const Document& doc, const Uuid& owner) {
  return collect_graph_properties(doc, owner, nullptr);
}
std::vector<GraphWriteProperty> graph_properties_for(const Document& doc, const Uuid& owner, std::span<const std::string> ids) {
  if (ids.empty()) return {};
  const auto family = graph_property_family(ids);
  const auto candidates = family.ids();
  return collect_graph_properties(doc, owner, &candidates);
}
std::optional<GraphWriteProperty> graph_property(const Document& doc, const Uuid& owner, std::string_view id) {
  const std::string wanted(id);
  const auto properties = graph_properties_for(doc, owner, std::span(&wanted, 1));
  const auto at = std::ranges::find(properties, id, &GraphWriteProperty::id);
  return at == properties.end() ? std::nullopt : std::optional{*at};
}
std::optional<GraphWriteProperty> graph_socket_property(std::span<const GraphWriteProperty> specs, std::string_view id) {
  if (const auto at = std::ranges::find(specs, id, &GraphWriteProperty::id); at != specs.end()) return *at;
  for (const auto& spec : specs) {
    if (spec.second.empty() || spec.resource != GraphResourceType{}) continue;
    const bool second = spec.second == id;
    if (!second && graph_property_first(spec) != id) continue;
    auto component = spec;
    component.id = std::string(id); component.second.clear();
    component.label += second ? " Y" : " X";
    return component;
  }
  return {};
}
std::vector<GraphWriteProperty> graph_read_properties(const Document& doc, const Uuid& owner) {
  auto result = graph_properties(doc, owner);
  if (doc.find_field(owner))
    result.insert(result.begin(), {std::string(kGraphField), "Field", 0, 1, AnimationValueType::number, {}, "Field", GraphResourceType::field});
  else if (doc.object_of(owner) && !doc.find_effector(owner))
    result.insert(result.begin(), {std::string(kGraphGeometry), "Geometry", 0, 0, AnimationValueType::number, {}, "Geometry", GraphResourceType::geometry});
  if (doc.object_of(owner) && doc.transform_of(owner)) {
    using T = AnimationValueType;
    constexpr double limit = 1e9;
    const auto pair = [](std::string_view id) { return std::string(id) + "_y"; };
    result.push_back({std::string(kGraphMotionVelocity), "Velocity", -limit, limit, T::number, pair(kGraphMotionVelocity), "Motion"});
    result.push_back({std::string(kGraphMotionSpeed), "Speed", 0, limit, T::number, {}, "Motion"});
    result.push_back({std::string(kGraphMotionAcceleration), "Acceleration", -limit, limit, T::number, pair(kGraphMotionAcceleration), "Motion"});
    result.push_back({std::string(kGraphMotionAngularVelocity), "Angular Velocity", -limit, limit, T::number, {}, "Motion"});
    result.push_back({std::string(kGraphMotionScaleRate), "Scale Rate", -limit, limit, T::number, pair(kGraphMotionScaleRate), "Motion"});
    for (std::size_t i = 0; i < kGraphWorldPose.size(); ++i) {
      const auto label = std::array{"Position X", "Position Y", "Direction"}[i];
      result.push_back({std::string(kGraphWorldPose[i]), label, -limit, limit, T::number, {}, "Pose · World"});
      result.push_back({std::string(kGraphOwnerLocalPose[i]), label, -limit, limit, T::number, {}, "Pose · Graph Owner Local"});
    }
  }
  return result;
}
std::string graph_property_first(const GraphWriteProperty& spec) {
  if (spec.second.empty()) return spec.id;
  auto first = spec.second; first.back() = 'x'; return first;
}
std::optional<GraphValue> graph_property_value(const Document& doc, const Uuid& owner, const GraphWriteProperty& spec) {
  const auto first = graph_property_base(doc, owner, graph_property_first(spec));
  if (!first) return {};
  if (!spec.second.empty()) {
    const auto second = graph_property_base(doc, owner, spec.second);
    if (second && std::holds_alternative<double>(*first) && std::holds_alternative<double>(*second))
      return Point{std::get<double>(*first), std::get<double>(*second)};
    return {};
  }
  return std::visit([](const auto& value) -> GraphValue { return value; }, *first);
}
std::string_view graph_property_type(const GraphWriteProperty& spec) {
  if (spec.resource == GraphResourceType::geometry) return "Geometry";
  if (spec.resource == GraphResourceType::field) return "Field";
  if (!spec.second.empty()) return "Vec2D";
  switch (spec.type) {
    case AnimationValueType::number: return "Number";
    case AnimationValueType::integer: return "Integer";
    case AnimationValueType::boolean: return "Boolean";
    case AnimationValueType::color: return "Color";
    default: return "String";
  }
}
std::size_t graph_property_port(const PropertyGraphNode& node, std::string_view property) {
  return static_cast<std::size_t>(std::ranges::find(node.input_properties, property) - node.input_properties.begin());
}
void configure_graph_properties(const Document& doc, const Uuid& owner, PropertyGraphNode& node) {
  if (!graph_has_reference(node.kind)) return;
  if (const auto target = resolve_graph_reference(doc, owner, node.reference))
    for (const auto& spec : graph_properties(doc, *target))
      if (graph_property_scope(graph_property_first(spec)) == node.scope &&
          graph_property_port(node, spec.id) == node.input_properties.size()) node.input_properties.push_back(spec.id);
  node.inputs.resize(std::max(std::size_t{5}, node.input_properties.size()));
}
}
