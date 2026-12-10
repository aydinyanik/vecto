#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/spatial.hpp"
#include "../application/deformer_property_eligibility.hpp"
#include "../application/generate_property_eligibility.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <type_traits>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using namespace std::string_view_literals;

constexpr std::array kExclusions{
    GraphModifierExclusion{"modifier.generate.path-offset", "Path Offset", "", ""},
    GraphModifierExclusion{"modifier.generate.resampler", "Resampler", "", ""},
    GraphModifierExclusion{"modifier.generate.rounding", "Rounding", "", ""},
    GraphModifierExclusion{"modifier.generate.trim", "Trim Curve", "", ""},
    GraphModifierExclusion{"modifier.generate.symmetry", "Symmetry", "", ""},
    GraphModifierExclusion{"modifier.generate.subdivide", "Subdivide", "", ""},
    GraphModifierExclusion{"modifier.generate.weld", "Weld", "", ""},
    GraphModifierExclusion{"modifier.generate.bridge", "Bridge", "", ""},
    GraphModifierExclusion{"modifier.generate.close-gaps", "Close Gaps", "", ""},
    GraphModifierExclusion{"modifier.generate.cloner", "Cloner", "", ""},
    GraphModifierExclusion{"modifier.deformer.bend", "Bend", "", ""},
    GraphModifierExclusion{"modifier.generate.repeat", "Repeat zone",
        "Repeats its child hierarchy; graphs express repetition with Loop zones.", ""},
    GraphModifierExclusion{"modifier.generate.repeat-step", "Repeat zone",
        "Reads the Repeat iteration of its child hierarchy; graphs use the Loop zone iteration.", ""},
    GraphModifierExclusion{"modifier.generate.particle-system", "Particle nodes",
        "Needs cross-frame simulation memory; graphs use the particle simulation nodes.", ""},
    GraphModifierExclusion{"modifier.generate.automata", "Automata", "", ""},
    GraphModifierExclusion{"modifier.generate.knife", "",
        "Not needed: Knife is a Boolean object; use Boolean Geometry.", ""},
    GraphModifierExclusion{"modifier.generate.bezier-handles", "",
        "Paints three parts with part-tagged appearance over its sources; graph geometry carries neither.",
        "Per-part output sockets and a source pass-through in the graph modifier evaluation."},
    GraphModifierExclusion{"modifier.generate.puzzle", "",
        "Cuts whole scene items (images, text, live effects) through shape clips; graph geometry carries only curves.",
        "A clipped scene-item output in the graph modifier evaluation."},
    GraphModifierExclusion{"modifier.deformer.stroke-width", "",
        "Changes stroke appearance, not geometry; graph geometry carries no stroke width.",
        "A width attribute convention consumed by graph stroke rendering."},
};
constexpr std::array kReferences{
    GraphModifierReference{"modifier.generate.image_trace", "Image", GraphModifierReferenceRole::image},
    GraphModifierReference{"modifier.deformer.rig-binding", "Rig Binding", GraphModifierReferenceRole::rig_binding},
};
using R = GraphModifierInputRole;
constexpr std::array kInputs{
    GraphModifierInput{"modifier.generate.maze-solution", 0, "Maze", R::maze},
    GraphModifierInput{"modifier.deformer.spline", 1, "Spline", R::guide_curve},
    GraphModifierInput{"modifier.deformer.spline", 2, "Rail", R::rail_curve},
    GraphModifierInput{"modifier.deformer.fit-to-curve", 1, "Curve", R::fit_curve},
    GraphModifierInput{"modifier.deformer.slice-extend", 1, "Cutters", R::cutters},
    GraphModifierInput{"modifier.generate.halftone", 1, "Shape", R::custom_shape},
    GraphModifierInput{"modifier.generate.circle-packing", 1, "Target", R::target_curve},
    GraphModifierInput{"modifier.generate.morph", 1, "Stop 2", R::morph_stop},
    GraphModifierInput{"modifier.generate.morph", 2, "Stop 3", R::morph_stop},
    GraphModifierInput{"modifier.generate.morph", 3, "Stop 4", R::morph_stop},
};
constexpr std::array kPropertyExclusions{
    GraphModifierPropertyExclusion{kExtendStabilize, "Stabilization re-evaluates upstream history across frames."},
    GraphModifierPropertyExclusion{kExtendFramesBack, "Stabilization re-evaluates upstream history across frames."},
    GraphModifierPropertyExclusion{kExtendFramesForward, "Stabilization re-evaluates upstream history across frames."},
    GraphModifierPropertyExclusion{"trail.thickness", "Graph geometry has no stroke width for the Trail thickness profile."},
    GraphModifierPropertyExclusion{"trail.remap_by", "Graph geometry has no stroke width for the Trail thickness profile."},
};

// Graph-only settings have no document property: the evaluator reads them itself.
bool graph_only(std::string_view id) { return id == kGraphHalftoneToneAttribute; }

struct Source {
  Document document{Document::make_new()};
  Uuid owner;
  bool deformer{};
  NativeGraphNodeType type;
};

bool excluded(std::string_view id) {
  return std::ranges::any_of(kExclusions, [&](const auto& entry) { return entry.type == id; });
}
bool property_excluded(std::string_view id) {
  return id == kNodeEnabled || id == kGenerateKind || id == kDeformerTargets ||
      id.starts_with(kGeneratedOutputPrefix) ||
      std::ranges::any_of(kPropertyExclusions, [&](const auto& entry) { return entry.property == id; });
}
bool discrete(const AnimationValue& value) {
  return std::holds_alternative<bool>(value) || std::holds_alternative<std::string>(value);
}
// Deformer cages are 2D in graphs, exactly like the Bend node.
bool cage_property(const Source& source, std::string_view id) {
  return source.deformer && id.starts_with("transform.") && !spatial_property(id);
}
bool eligible(const Document& document, const Source& source, std::string_view id) {
  if (property_excluded(id)) return false;
  if (cage_property(source, id)) return true;
  if (source.deformer) {
    const auto* bend = document.find_bend(source.owner);
    return bend && deformer_property_eligible(*bend, id);
  }
  const auto* generate = document.find_generate_modifier(source.owner);
  return generate && generate_property_eligible(*generate, id);
}

// Bounds and choices come from the native typed animation tables.
template<class Intent>
void native_metadata(NativeGraphProperty& spec, const Intent& value) {
  [[maybe_unused]] const auto kind = value.kind;
  using Kind [[maybe_unused]] = decltype(kind);
  [[maybe_unused]] constexpr double limit = (std::numeric_limits<double>::max)();
  [[maybe_unused]] constexpr double positive = (std::numeric_limits<double>::min)();
  const auto bound = [](double table, double registry) { return std::abs(table) >= 1e300 ? registry : table; };
  const std::string_view property = spec.id;
#define VECTO_PARAMETER_NUMBER(P, M, L, H, E) do { if (property == P) { \
    spec.minimum = bound(double(L), spec.minimum); spec.maximum = bound(double(H), spec.maximum); return; } } while (false);
#define VECTO_PARAMETER_INTEGER VECTO_PARAMETER_NUMBER
#define VECTO_PARAMETER_BOOL(P, M, E) do { if (property == P) return; } while (false);
#define VECTO_PARAMETER_CHOICE(P, M, NAME, PARSE, E) do { if (property == P) { spec.choices.clear(); \
    for (int i = 0; i < 256; ++i) { const auto name = NAME(static_cast<std::remove_cvref_t<decltype(value.M)>>(i)); \
      const auto parsed = PARSE(name); if (!parsed || int(*parsed) != i) break; \
      if (i) { spec.choices += '|'; } spec.choices += name; } return; } } while (false);
  if constexpr (std::is_same_v<Intent, BendIntent>) {
#include "vecto/core/deformer_animation_properties.inc"
  } else {
#include "vecto/core/generate_animation_properties.inc"
  }
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
}

bool apply_values(Document& document, const Source& source, const std::vector<AnimationValue>& values) {
  if (values.size() != source.type.properties.size()) return false;
  // Modes govern which numeric settings exist and how they are sampled.
  for (bool modes : {true, false}) for (std::size_t i = 0; i < values.size(); ++i) {
    const auto& field = source.type.properties[i];
    if (discrete(field.initial) != modes) continue;
    if (graph_only(field.id)) {
      const auto* text = std::get_if<std::string>(&values[i]);
      if (!text || !valid_graph_string(*text)) return false;
      continue;
    }
    if (field.initial.index() != values[i].index() || !finite_animation_value(values[i])) return false;
    if (const auto* v = std::get_if<double>(&values[i]); v && (*v < field.minimum || *v > field.maximum)) return false;
    if (const auto* v = std::get_if<std::int64_t>(&values[i]); v && (double(*v) < field.minimum || double(*v) > field.maximum)) return false;
    if (values[i] != field.initial && !apply_graph_property_sample(document, {{}, source.owner, field.id, values[i]})) return false;
  }
  return true;
}

void collect_properties(Source& source) {
  const auto& registry = property_definitions();
  std::vector<std::string_view> ids;
  const auto add_eligible = [&](const Document& document) {
    bool grew = false;
    for (const auto& property : registry)
      if (std::ranges::find(ids, property.id) == ids.end() && eligible(document, source, property.id)) {
        const auto initial = animation_base_value(source.document, source.owner, property.id);
        if (!initial || (std::holds_alternative<std::string>(*initial) && property.options.empty() &&
            property.choices.empty() && !procedural_animation_property(property.id))) continue;
        ids.push_back(property.id); grew = true;
      }
    return grew;
  };
  add_eligible(source.document);
  const auto describe = [&](std::string_view id) {
    const auto& definition = *find_property_definition(id);
    NativeGraphProperty spec{std::string(id), std::string(definition.label),
        *animation_base_value(source.document, source.owner, id), definition.choices,
        definition.minimum, definition.maximum, definition.step};
    if (spec.choices.empty())
      for (const auto& option : definition.options) {
        if (!spec.choices.empty()) spec.choices += '|';
        spec.choices += option.value;
      }
    if (source.deformer) native_metadata(spec, *source.document.find_bend(source.owner));
    else native_metadata(spec, *source.document.find_generate_modifier(source.owner));
    if (cage_property(source, id)) {
      spec.label = id == kTransformPositionX ? "Translation X" : id == kTransformPositionY ? "Translation Y" :
          id == kTransformOriginX ? "Pivot X" : id == kTransformOriginY ? "Pivot Y" : spec.label;
      spec.label = "Cage " + spec.label;
    }
    return spec;
  };
  // Settings revealed by a mode (Draw Order: Random reveals Seed) belong to the
  // node too; their visibility follows the mode at evaluation time.
  for (int round = 0; round < 4; ++round) {
    bool grew = false;
    const auto known = ids;
    for (const auto id : known) {
      const auto spec = describe(id);
      std::vector<AnimationValue> options;
      if (std::holds_alternative<bool>(spec.initial)) options = {true, false};
      else if (std::holds_alternative<std::string>(spec.initial))
        for (std::size_t begin = 0; begin <= spec.choices.size() && !spec.choices.empty();) {
          const auto end = std::min(spec.choices.find('|', begin), spec.choices.size());
          options.emplace_back(spec.choices.substr(begin, end - begin));
          begin = end + 1;
        }
      for (const auto& option : options) {
        auto document = source.document;
        if (apply_graph_property_sample(document, {{}, source.owner, std::string(id), option}))
          grew = add_eligible(document) || grew;
      }
    }
    if (!grew) break;
  }
  std::ranges::stable_sort(ids, {}, [&](std::string_view id) {
    return std::ranges::find(registry, id, &PropertyDefinition::id) - registry.begin();
  });
  for (const auto id : ids) {
    auto spec = describe(id);
    // A string setting without choices is a reference or text, not an authored mode.
    if (std::holds_alternative<std::string>(spec.initial) && spec.choices.empty()) continue;
    source.type.properties.push_back(std::move(spec));
  }
}

const std::vector<Source>& sources() {
  static const auto value = [] {
    std::vector<Source> result;
    const auto append = [&](std::string id, bool deformer, auto create) {
      if (excluded(id)) return;
      Source source;
      source.deformer = deformer;
      source.owner = create(source.document, HierarchyTarget{source.document.artboards().front().id});
      source.type.id = std::move(id);
      if (deformer) source.type.label = source.document.find_bend(source.owner)->name;
      else source.type.label = source.document.find_generate_modifier(source.owner)->name;
      collect_properties(source);
      if (source.type.id == "modifier.generate.halftone") {
        // Graph geometry has no rendered color: tone is read from a named attribute.
        auto& properties = source.type.properties;
        const auto channel = std::ranges::find(properties, std::string_view{"halftone.channel"}, &NativeGraphProperty::id);
        properties.insert(channel == properties.end() ? properties.end() : channel + 1,
            NativeGraphProperty{std::string(kGraphHalftoneToneAttribute), "Tone Attribute", std::string{}});
      }
      result.push_back(std::move(source));
    };
    for (int i = 0;; ++i) {
      const auto kind = static_cast<GenerateModifierKind>(i);
      const auto name = generate_modifier_kind_name(kind);
      if (parse_generate_modifier_kind(name) != kind) break;
      append("modifier.generate." + std::string(name), false, [&](Document& document, const HierarchyTarget& target) {
        return document.create_generate_modifier(kind, target);
      });
    }
    for (int i = 0;; ++i) {
      const auto kind = static_cast<DeformerKind>(i);
      const auto name = deformer_kind_name(kind);
      if (parse_deformer_kind(name) != kind) break;
      append("modifier.deformer." + std::string(name), true, [&](Document& document, const HierarchyTarget& target) {
        return document.create_deformer(kind, target);
      });
    }
    return result;
  }();
  return value;
}
const Source* source_for(std::string_view id) {
  const auto& all = sources();
  const auto at = std::ranges::find_if(all, [&](const auto& source) { return source.type.id == id; });
  return at == all.end() ? nullptr : &*at;
}
}

std::span<const GraphModifierExclusion> graph_modifier_exclusions() noexcept { return kExclusions; }
std::vector<GraphModifierInput> graph_modifier_inputs(std::string_view type) {
  std::vector<GraphModifierInput> result;
  for (const auto& input : kInputs) if (input.type == type) result.push_back(input);
  return result;
}
bool graph_modifier_image_input(const PropertyGraphNode& node, std::size_t port) noexcept {
  return port == 0 && node.kind == PropertyGraphNodeKind::modifier && node.native_type == "modifier.generate.image_trace";
}
std::string graph_modifier_input_label(const PropertyGraphNode& node, std::size_t port) {
  if (graph_modifier_image_input(node, port)) return "Image";
  for (const auto& input : graph_modifier_inputs(node.native_type))
    if (input.port == port) return std::string(input.label);
  return "Geometry";
}
const GraphModifierReference* graph_modifier_reference(std::string_view type) noexcept {
  const auto at = std::ranges::find(kReferences, type, &GraphModifierReference::type);
  return at == kReferences.end() ? nullptr : &*at;
}
const GraphModifierReference* graph_modifier_reference(const PropertyGraphNode& node) noexcept {
  return node.kind == PropertyGraphNodeKind::modifier ? graph_modifier_reference(node.native_type) : nullptr;
}
bool graph_node_has_target(const PropertyGraphNode& node) noexcept {
  // A Camera Projection's camera (shader-graph.md 5.5) is a stored reference, picked in Attributes.
  return graph_has_target(node.kind) || graph_modifier_reference(node) ||
      node.kind == PropertyGraphNodeKind::shader_camera_projection;
}
namespace {
std::size_t extra_inputs(std::string_view type) {
  return static_cast<std::size_t>(std::ranges::count_if(kInputs, [&](const auto& input) { return input.type == type && input.port > 0; }));
}
}
std::span<const GraphModifierPropertyExclusion> graph_modifier_property_exclusions() noexcept {
  return kPropertyExclusions;
}
std::span<const NativeGraphNodeType> graph_modifier_types() {
  static const auto types = [] {
    std::vector<NativeGraphNodeType> result;
    for (const auto& source : sources()) result.push_back(source.type);
    return result;
  }();
  return types;
}
const NativeGraphNodeType* graph_modifier_type(std::string_view id) {
  const auto types = graph_modifier_types();
  const auto at = std::ranges::find(types, id, &NativeGraphNodeType::id);
  return at == types.end() ? nullptr : &*at;
}
bool configure_graph_modifier(PropertyGraphNode& node, std::string_view id) {
  const auto* type = graph_modifier_type(id);
  if (!type) return false;
  node.kind = PropertyGraphNodeKind::modifier; node.native_type = id;
  node.native_values.clear(); node.input_properties.clear(); node.input_outputs.clear();
  node.trim_profiles = {}; node.shape_profile.clear();
  node.input_properties.push_back("geometry.0");
  for (std::size_t i = 1; i <= extra_inputs(id); ++i) node.input_properties.push_back("geometry." + std::to_string(i));
  for (const auto& property : type->properties) {
    node.input_properties.push_back(property.id); node.native_values.push_back(property.initial);
  }
  node.inputs.assign(std::max(std::size_t{5}, node.input_properties.size()), {});
  return true;
}
bool valid_graph_modifier(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  if (!source || node.kind != PropertyGraphNodeKind::modifier) return false;
  const auto geometry = extra_inputs(node.native_type) + 1;
  const auto settings = source->type.properties.size() + geometry;
  if (node.input_properties.size() < settings) return false;
  for (std::size_t i = 0; i < geometry; ++i)
    if (node.input_properties[i] != "geometry." + std::to_string(i)) return false;
  for (std::size_t i = 0; i < source->type.properties.size(); ++i)
    if (node.input_properties[i + geometry] != source->type.properties[i].id) return false;
  auto document = source->document;
  // A deformer's Field sockets follow its settings (MAT-012); Generate kinds have none.
  return apply_values(document, *source, node.native_values) && graph_node_field_sockets_valid(node, settings);
}
std::vector<bool> graph_modifier_visible_properties(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  if (!source) return {};
  auto document = source->document;
  if (!apply_values(document, *source, node.native_values)) return {};
  std::vector<bool> result;
  for (const auto& property : source->type.properties)
    result.push_back(graph_only(property.id) || eligible(document, *source, property.id));
  return result;
}
bool valid_graph_modifier_value(const PropertyGraphNode& node, std::string_view field, const AnimationValue& value) {
  const auto* source = source_for(node.native_type);
  if (!source) return false;
  const auto index = graph_native_property_index(node, field);
  if (index >= node.native_values.size()) return false;
  auto values = node.native_values; values[index] = value;
  auto document = source->document;
  return apply_values(document, *source, values);
}
std::optional<GraphNativeSource> configured_graph_modifier(const PropertyGraphNode& node,
    const std::vector<AnimationValue>& settings) {
  const auto* source = source_for(node.native_type);
  if (!source) return std::nullopt;
  GraphNativeSource result{source->document, source->owner, {}, &source->type};
  if (!apply_values(result.document, *source, settings)) return std::nullopt;
  return result;
}
}
