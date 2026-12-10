#include "vecto/core/node_graph_effectors.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/property_definitions.hpp"
#include "../application/effector_property_eligibility.hpp"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace vecto::core {
namespace {
constexpr std::array kExclusions{
    GraphEffectorExclusion{"effector.sampler",
        "Samples the rendered appearance of its own probe artwork; graph geometry carries no appearance.",
        "An appearance-probe resolver over graph geometry attributes and an owned probe geometry socket."},
    GraphEffectorExclusion{"effector.text",
        "Acts on Text letters, words and lines; graph Cloner members are not Text.",
        "Text letter members with grouping and selection outputs in graph geometry."},
};

struct Source {
  Document document{Document::make_new()};
  Uuid owner;
  NativeGraphNodeType type;
};

bool excluded(std::string_view id) {
  return std::ranges::any_of(kExclusions, [&](const auto& entry) { return entry.type == id; });
}
bool discrete(const AnimationValue& value) {
  return std::holds_alternative<bool>(value) || std::holds_alternative<std::string>(value);
}
bool eligible(const Document& document, const Source& source, std::string_view id) {
  if (id == kNodeEnabled || id == kEffectorKind) return false;
  const auto* effector = document.find_effector(source.owner);
  return effector && effector_property_eligible(*effector, id);
}

// Bounds and choices come from the native typed animation table.
void native_metadata(NativeGraphProperty& spec, const EffectorIntent& value) {
  graph_procedural_property_metadata(spec, value.shader_noise, value);
  [[maybe_unused]] const auto kind = value.kind;
  using Kind [[maybe_unused]] = decltype(kind);
  const auto bound = [](double table, double registry) { return std::abs(table) >= 1e300 ? registry : table; };
  const std::string_view property = spec.id;
#define VECTO_PARAMETER_NUMBER(P, M, L, H, E) do { if (property == P) { \
    spec.minimum = bound(double(L), spec.minimum); spec.maximum = bound(double(H), spec.maximum); return; } } while (false);
#define VECTO_PARAMETER_INTEGER VECTO_PARAMETER_NUMBER
#define VECTO_PARAMETER_BOOL(P, M, E) do { if (property == P) return; } while (false);
// Effector name functions index fixed tables, so choices come from the registry options.
#define VECTO_PARAMETER_CHOICE(P, M, NAME, PARSE, E) do { if (property == P) return; } while (false);
#include "vecto/core/effector_animation_properties.inc"
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
}

bool reference_setting(std::string_view id) { return id == kEffectorTarget || id == kEffectorSpline; }
// References are checked for form here; evaluation resolves them in the graph's document.
bool apply_values(Document& document, const Source& source, std::span<const AnimationValue> values) {
  if (values.size() != source.type.properties.size()) return false;
  for (std::size_t i = 0; i < values.size(); ++i) if (reference_setting(source.type.properties[i].id)) {
    const auto* text = std::get_if<std::string>(&values[i]);
    if (!text || (!text->empty() && !is_uuid_v7(*text))) return false;
  }
  // Modes govern which numeric settings exist and how they are sampled.
  for (bool modes : {true, false}) for (std::size_t i = 0; i < values.size(); ++i) {
    const auto& field = source.type.properties[i];
    if (discrete(field.initial) != modes || reference_setting(field.id)) continue;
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
    native_metadata(spec, *source.document.find_effector(source.owner));
    return spec;
  };
  // Settings revealed by a mode belong to the node too; their visibility
  // follows the mode at evaluation time.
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
    // A string setting without choices is a reference, audio locator or text.
    if (std::holds_alternative<std::string>(spec.initial) && spec.choices.empty()) continue;
    source.type.properties.push_back(std::move(spec));
  }
}

const std::vector<Source>& sources() {
  static const auto value = [] {
    std::vector<Source> result;
    for (int i = 0; i <= static_cast<int>(EffectorKind::text); ++i) {
      const auto kind = static_cast<EffectorKind>(i);
      const auto name = effector_kind_name(kind);
      auto id = "effector." + std::string(name);
      if (excluded(id)) continue;
      Source source;
      source.owner = source.document.create_effector(kind, HierarchyTarget{source.document.artboards().front().id});
      if (source.owner.empty()) continue;
      source.type.id = std::move(id);
      source.type.label = source.document.find_effector(source.owner)->name;
      collect_properties(source);
      // Target and Spline pick their object per item; without one the native fallback applies.
      if (kind == EffectorKind::target) source.type.properties.insert(source.type.properties.begin(),
          NativeGraphProperty{std::string(kEffectorTarget), "Target", std::string{}});
      if (kind == EffectorKind::spline) source.type.properties.insert(source.type.properties.begin(),
          NativeGraphProperty{std::string(kEffectorSpline), "Spline", std::string{}});
      result.push_back(std::move(source));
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

std::span<const GraphEffectorExclusion> graph_effector_exclusions() noexcept { return kExclusions; }
std::span<const NativeGraphNodeType> graph_effector_types() {
  static const auto types = [] {
    std::vector<NativeGraphNodeType> result;
    for (const auto& source : sources()) result.push_back(source.type);
    return result;
  }();
  return types;
}
const NativeGraphNodeType* graph_effector_type(std::string_view id) {
  const auto* source = source_for(id);
  return source ? &source->type : nullptr;
}
bool valid_graph_effector_settings(std::string_view type, std::span<const AnimationValue> values) {
  const auto* source = source_for(type);
  if (!source) return false;
  auto document = source->document;
  return apply_values(document, *source, values);
}
std::vector<bool> graph_effector_visible_settings(std::string_view type, std::span<const AnimationValue> values) {
  const auto* source = source_for(type);
  if (!source) return {};
  auto document = source->document;
  if (!apply_values(document, *source, values)) return {};
  std::vector<bool> result;
  for (const auto& property : source->type.properties)
    result.push_back(reference_setting(property.id) || eligible(document, *source, property.id));
  return result;
}
std::optional<GraphNativeSource> configured_graph_effector(std::string_view type, std::span<const AnimationValue> values) {
  const auto* source = source_for(type);
  if (!source) return {};
  GraphNativeSource result{source->document, source->owner, {}, &source->type};
  if (!apply_values(result.document, *source, values)) return {};
  return result;
}
}
