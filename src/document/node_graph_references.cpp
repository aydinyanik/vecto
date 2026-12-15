#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
std::vector<Uuid> graph_objects(const Document& document) {
  std::vector<Uuid> result;
  const auto visit = [&](auto&& self, const Uuid& id) -> void {
    if (const auto* object = document.object_of(id)) {
      result.push_back(id);
      for (const auto& child : object->children) self(self, child);
    }
  };
  for (const auto& board : document.artboards()) for (const auto& child : board.children) visit(visit, child);
  return result;
}
bool Document::has_node_graphs() const noexcept {
  const auto any = [](const auto& values) {
    return std::ranges::any_of(values, [](const auto& value) { return !value.node_graphs.empty(); });
  };
  return any(physics_forces_) || any(physics_constraints_) || any(texts_) ||
         any(groups_) || any(instances_) || any(bends_) || any(booleans_) || any(blends_) ||
         any(generate_modifiers_) || any(effectors_) || any(fields_) || any(primitives_) ||
         any(paths_) || any(images_) || any(paint_layers_) || any(point_generators_) || any(point_clouds_) ||
         any(masks_) || any(splines_3d_);
}
std::optional<AnimationValue> graph_property_base(const Document& doc, const Uuid& owner, std::string_view id) {
  if (id == kGraphTextContent) {
    if (const auto* text = doc.find_text(owner)) return text->content;
    return {};
  }
  if (id == kImageSource) {
    const auto* image = doc.raster.find_image(owner);
    if (!image || !image_source_target(*image)) return {};
    return image->data_file.empty() ? image->locator : image->data_file;
  }
  return animation_base_value(doc, graph_property_owner(doc, owner, id), id);
}
void apply_graph_writes(Document& doc, const std::vector<AnimationSample>& writes,
                        std::uint64_t revision, const std::vector<Uuid>& changed_owners) {
  // Content replacement uses the existing UTF-8/range/style remapping semantics,
  // on the disposable evaluation document only. Source text remains structural.
  for (const auto& write : writes) if (write.property == kGraphTextContent)
    if (const auto* value = std::get_if<std::string>(&write.value); value && valid_graph_string(*value))
      if (auto* text = doc.mutable_find<TextIntent>(write.owner); text && text->content != *value) {
        auto replacement = *text;
        if (replace_text_range(replacement, 0, replacement.content.size(), *value)) *text = std::move(replacement);
      }
  // A file named by a Data Source shows on the evaluation copy only (data-sources.md 6.4).
  for (const auto& write : writes) if (write.property == kImageSource)
    if (const auto* value = std::get_if<std::string>(&write.value))
      if (auto* image = doc.mutable_find<ImageIntent>(write.owner); image && image->data_file != *value) image->data_file = *value;
  apply_animation_samples(doc, writes, revision, changed_owners);
}
std::string graph_canonical_property(const Document& doc, const Uuid& owner, std::string_view property) {
  const auto component = parse_color_component_property(property);
  const auto color = component ? component->color_property : property;
  if (color == kBaseFillColor) if (const auto* entries = doc.appearance.appearance_entries({AppearanceOwnerKind::base, owner}))
    for (const auto& entry : *entries) if (entry.kind == AppearanceEntryKind::fill) {
      const auto base = "appearance.entry." + entry.id.text() + ".color";
      return component ? color_component_animation_property(base, component->component) : base;
    }
  return std::string(property);
}
bool graph_properties_overlap(const Document& doc, const Uuid& owner, std::string_view a, std::string_view b) {
  const auto ca = graph_canonical_property(doc, owner, a), cb = graph_canonical_property(doc, owner, b);
  if (ca == cb) return true;
  const auto ac = parse_color_component_property(ca), bc = parse_color_component_property(cb);
  return (ac && ac->color_property == cb) || (bc && bc->color_property == ca);
}
std::optional<Uuid> resolve_graph_reference(const Document& doc, const Uuid& owner,
                                          const GraphObjectReference& ref, std::string* error) {
  const auto fail = [&](std::string message) -> std::optional<Uuid> { if (error) *error = std::move(message); return {}; };
  if (ref.absolute) {
    if (!ref.target.empty() && doc.object_of(ref.target)) return ref.target;
    return fail("Absolute object reference is missing. Pick an object explicitly.");
  }
  Uuid current = owner;
  for (const auto& name : ref.path) {
    const auto* object = doc.object_of(current);
    if (!object) return fail("Relative path has no object at this step.");
    if (name.empty()) {
      if (!object->parent || !doc.object_of(*object->parent)) return fail("Owner-relative Parent does not resolve to an object.");
      current = *object->parent;
    } else {
      std::optional<Uuid> found;
      for (const auto& child : object->children) {
        const auto* candidate = doc.object_of(child);
        if (candidate && candidate->name == name) {
          if (found) return fail("Ambiguous direct child: " + name);
          found = child;
        }
      }
      if (!found) return fail("Missing direct child: " + name);
      current = *found;
    }
  }
  if (!doc.object_of(current)) return fail("Graph owner no longer exists.");
  return current;
}
std::string graph_reference_path(const GraphObjectReference& ref) {
  std::string path = "Owner";
  for (const auto& step : ref.path) {
    if (step.empty()) path += "/Parent";
    else {
      path += "/Child(\"";
      for (const auto c : step) { if (c == '\\' || c == '"') path += '\\'; path += c; }
      path += "\")";
    }
  }
  return path;
}
std::optional<std::vector<std::string>> parse_graph_reference_path(std::string_view path) {
  if (!path.starts_with("Owner")) return {};
  path.remove_prefix(5);
  std::vector<std::string> steps;
  while (!path.empty()) {
    if (path.starts_with("/Parent")) { steps.emplace_back(); path.remove_prefix(7); }
    else if (path.starts_with("/Child(\"")) {
      path.remove_prefix(8);
      std::string name;
      while (!path.empty() && path.front() != '"') {
        if (path.front() == '\\') { path.remove_prefix(1); if (path.empty()) return {}; }
        name += path.front(); path.remove_prefix(1);
      }
      if (name.empty() || !path.starts_with("\")")) return {};
      path.remove_prefix(2); steps.push_back(std::move(name));
    } else return {};
  }
  return steps;
}
bool rename_graph_references(Document& doc, const Uuid& renamed, std::string_view name) {
  // Preflight every placement before changing shared selectors. Different owners
  // may resolve one shared Child step to different objects.
  if (!doc.has_node_graphs()) return true;
  struct SelectorUse final {
    bool renamed{}, other{};
  };
  std::map<std::string*, SelectorUse> selectors;
  for (const auto& owner : graph_objects(doc)) {
    std::unordered_set<Uuid> visited;
    const auto visit = [&](auto&& self, NodeGraphTag& graph, unsigned depth) -> bool {
      if (depth > 32) return false;
      if (!visited.insert(graph.id).second) return true;
      for (const auto& stored : graph.nodes) {
        auto* node = graph_node_settings(graph, stored.id);
        if (!node) continue;
        if (node->kind == PropertyGraphNodeKind::group) {
          auto* child = doc.mutable_find<NodeGraphTag>(node->group_definition);
          if (child && !self(self, *child, depth + 1)) return false;
        }
        if (!graph_node_has_target(*node) || node->reference.absolute) continue;
        GraphObjectReference prefix;
        for (auto& step : node->reference.path) {
          prefix.path.push_back(step);
          if (step.empty()) continue;
          auto& use = selectors[&step];
          const auto resolved = resolve_graph_reference(doc, owner, prefix);
          if (resolved && *resolved == renamed) use.renamed = true;
          else use.other = true;
        }
      }
      return true;
    };
    auto* object = doc.mutable_object_of(owner);
    for (auto& attached : object->node_graphs) {
      const auto* source = graph_instance_source(doc, attached);
      if (!source) continue;
      auto* graph = source == &attached ? &attached :
          mutable_node_graph(doc, {attached.instance_owner, attached.instance_tag});
      if (graph && !visit(visit, *graph, 0)) return false;
    }
  }
  for (const auto& [selector, use] : selectors) {
    if (use.renamed && use.other) return false;
  }
  for (const auto& [selector, use] : selectors) {
    if (use.renamed) *selector = name;
  }
  return true;
}
std::string_view graph_input_label(PropertyGraphNodeKind kind, std::size_t port) {
  using K = PropertyGraphNodeKind;
  if (kind == K::read_at_time) return "Time (s)";
  if (graph_node_family(kind) == K::track_sample) return port == 1 ? "Solved Point" : "Hold";
  if (kind == K::solved_camera_sample) return "Hold";
  if (graph_node_family(kind) == K::landmark_sample) return "Distance";
  if (graph_node_family(kind) == K::surface_sample)
    return port < 5 ? std::array<std::string_view, 5>{"Hold", "Top Left", "Top Right", "Bottom Right", "Bottom Left"}[port]
                    : std::string_view{};
  if (kind == K::surface_stabilize)
    return port < 5 ? std::array<std::string_view, 5>{"Hold", "Smooth", "Auto Scale", "Smoothing", "Reference Frame"}[port]
                    : std::string_view{};
  if (kind == K::roll_on_surface) return std::array<std::string_view, 4>{"Geometry", "Position", "Start X", "Start Rotation"}[port];
  if (kind == K::curve_map) return std::array<std::string_view, 5>{"Value", "In Min", "In Max", "Out Min", "Out Max"}[port];
  if (graph_is_vector_math(kind)) {
    if (port == 3) return kind == K::vector_refract ? "IOR" : "Scale";
    if (kind == K::vector_power) return port == 0 ? "Base" : "Exponent";
    if (kind == K::vector_multiply_add) return std::array<std::string_view, 3>{"Vector", "Multiplier", "Addend"}[port];
    if (kind == K::vector_faceforward) return std::array<std::string_view, 3>{"Vector", "Incident", "Reference"}[port];
    if (kind == K::vector_wrap) return std::array<std::string_view, 3>{"Vector", "Max", "Min"}[port];
    if (kind == K::vector_snap && port == 1) return "Increment";
    return port == 0 ? "Vector A" : "Vector B";
  }
  if (kind == K::output_geometry) return "Geometry";
  if (kind == K::output_particles) return "Particles";
  if (kind == K::viewer) return "Value";
  if (graph_is_raycast(kind)) return std::array<std::string_view, 5>{"Origin X", "Origin Y", "Angle", "Max Distance", "Min Distance"}[port];
  if (kind == K::sample_field) return std::array<std::string_view, 6>{"Sample X", "Sample Y", "Member Index", "Member Count", "Random ID", "Field"}[port];
  if (kind == K::vector2) return port == 0 ? "X" : "Y";
  if (kind == K::vector3) return std::array<std::string_view, 3>{"X", "Y", "Z"}[port];
  if (kind == K::vector3_x || kind == K::vector3_y || kind == K::vector3_z) return "Vector3";
  if (kind == K::color) return std::array<std::string_view, 4>{"Linear Red", "Linear Green", "Linear Blue", "Alpha"}[port];
  if (kind == K::select) return std::array<std::string_view, 3>{"Condition", "If True", "If False"}[port];
  if (kind == K::noise) return port < 4 ? std::array<std::string_view, 4>{"Sample X", "Sample Y", "Domain Width", "Domain Height"}[port] : graph_noise_input_field(port);
  if (kind == K::vector_x || kind == K::vector_y) return "Vector2";
  if (kind == K::color_red || kind == K::color_green || kind == K::color_blue || kind == K::color_alpha) return "Color";
  if (kind == K::to_number) return "Integer / Boolean";
  if (kind == K::to_string) return "Value";
  if (kind == K::format) return std::array<std::string_view, 5>{"Template", "{0}", "{1}", "{2}", "{3}"}[port];
  if (kind == K::substring) return std::array<std::string_view, 3>{"Text", "Start", "Length"}[port];
  if (kind == K::replace) return std::array<std::string_view, 3>{"Text", "Find", "Replacement"}[port];
  if (graph_string_input(kind, port) && kind != K::concatenate) return "Text";
  if (kind == K::clamp) return std::array<std::string_view, 3>{"Value", "Minimum", "Maximum"}[port];
  if (kind == K::lerp) return std::array<std::string_view, 3>{"A", "B", "Factor"}[port];
  if (kind == K::map_range) return std::array<std::string_view, 5>{"Value", "Input Min", "Input Max", "Output Min", "Output Max"}[port];
  return std::array<std::string_view, 5>{"A", "B", "C", "D", "E"}[port];
}
} // namespace vecto::core
