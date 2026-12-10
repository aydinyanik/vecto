#include "vecto/core/graph_shader.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <cmath>
#include "../application/generate_property_eligibility.hpp"
#include "node_graph_cloner_values.hpp"
#include "node_graph_blend_values.hpp"
#include <limits>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
struct Source {
  Document document{Document::make_new()};
  Uuid owner;
  Uuid stroke;
  K kind;
  NativeGraphNodeType type;
};
const std::vector<Source>& sources() {
  static const auto value = [] {
    std::vector<Source> result;
    for (const auto kind : {K::boolean_geometry, K::combine_geometry, K::bounds, K::set_appearance, K::expand_stroke, K::path_offset, K::trim_curve, K::rounding, K::resampler, K::subdivide, K::reverse_curve, K::weld, K::bridge, K::close_gaps, K::cloner, K::symmetry, K::blend_geometry, K::bend, K::automata}) {
      Source source; source.kind = kind;
      const HierarchyTarget target{source.document.artboards().front().id};
      source.owner = kind == K::boolean_geometry ? source.document.create_boolean(target) :
          kind == K::bend ? source.document.create_bend(target) :
          kind == K::blend_geometry ? source.document.create_blend(target) :
          kind == K::cloner ? source.document.create_generate_modifier(GenerateModifierKind::cloner, target) :
          kind == K::automata ? source.document.create_generate_modifier(GenerateModifierKind::automata, target) :
          kind == K::symmetry ? source.document.create_generate_modifier(GenerateModifierKind::symmetry, target) :
          kind == K::path_offset ? source.document.create_generate_modifier(GenerateModifierKind::path_offset, target) :
          kind == K::trim_curve ? source.document.create_generate_modifier(GenerateModifierKind::trim, target) :
          kind == K::rounding ? source.document.create_generate_modifier(GenerateModifierKind::rounding, target) :
          kind == K::resampler ? source.document.create_generate_modifier(GenerateModifierKind::resampler, target) :
          kind == K::subdivide ? source.document.create_generate_modifier(GenerateModifierKind::subdivide, target) :
          kind == K::weld ? source.document.create_generate_modifier(GenerateModifierKind::weld, target) :
          kind == K::bridge ? source.document.create_generate_modifier(GenerateModifierKind::bridge, target) :
          kind == K::close_gaps ? source.document.create_generate_modifier(GenerateModifierKind::close_gaps, target) :
          source.document.create_rectangle(target);
      const auto* type = graph_node_type(kind); source.type.id = type->id; source.type.label = type->label;
      if (kind == K::bounds) {
        source.type.properties = {
            {std::string(kGraphBoundsLinkedMargins), "Link Margins", true},
            {std::string(kGraphBoundsTop), "Top", 0., {}, -1000000, 1000000},
            {std::string(kGraphBoundsLeft), "Left", 0., {}, -1000000, 1000000},
            {std::string(kGraphBoundsRight), "Right", 0., {}, -1000000, 1000000},
            {std::string(kGraphBoundsBottom), "Bottom", 0., {}, -1000000, 1000000}};
      }
      if (kind == K::set_appearance) {
        source.type.properties = {
            {std::string(kGraphSetAppearanceFill), "Set Fill", true},
            {std::string(kGraphSetAppearanceStroke), "Set Stroke", true}};
      }
      if (kind == K::expand_stroke) {
        source.stroke = source.document.appearance.add_appearance_entry({AppearanceOwnerKind::base, source.owner}, AppearanceEntryKind::stroke);
        const auto property = stroke_animation_property(source.stroke, "stroke_width");
        auto field = std::string_view(property);
        const auto& stroke = *stroke_animation_target(source.document, source.owner, field);
        // Select the operation's settings; defaults, bounds and enum names remain
        // owned by the native stroke model and its animation visitor.
        for (const auto& [id, label] : {std::pair{"stroke_width", "Width"}, {"stroke_cap", "Cap"},
             {"stroke_join", "Join"}, {"miter_limit", "Miter Limit"}}) {
          visit_stroke_animation_field(stroke, id, [&](const auto& member, double low, double high) {
            std::string choices;
            if constexpr (std::is_enum_v<std::remove_cvref_t<decltype(member)>>)
              for (const auto& [mode, name] : stroke_animation_modes<std::remove_cvref_t<decltype(member)>>()) {
                if (!choices.empty()) choices += '|';
                choices += name;
              }
            source.type.properties.push_back({id, label, stroke_animation_value(member), choices, low, high, 1});
            return true;
          });
        }
      }
      for (const auto& property : property_definitions()) {
        // Graph Bend cages are 2D; the Bend object's 3D channels have no effect here.
        const bool eligible = kind == K::bend ? ((property.id.starts_with("bend.") || property.id.starts_with("transform.")) && !spatial_property(property.id)) :
            kind == K::blend_geometry ? graph_blend_property(property.id) :
            kind == K::cloner ? graph_cloner_property(property.id) :
            kind == K::automata ? graph_automata_property(property.id) :
            kind == K::symmetry ? property.id.starts_with("symmetry.") :
            kind == K::boolean_geometry ? (property.id == kBooleanMode || property.id == kBooleanCompoundWindingRule) :
            kind == K::trim_curve ? property.id.starts_with("trim.") :
            kind == K::rounding ? property.id.starts_with("rounding.") :
            kind == K::resampler ? property.id.starts_with("resampler.") :
            kind == K::subdivide ? property.id.starts_with("subdivide.") :
            kind == K::weld ? property.id == kWeldDistance :
            kind == K::bridge ? property.id.starts_with("bridge.") :
            kind == K::close_gaps ? property.id.starts_with("close_gaps.") :
            kind == K::path_offset && (property.id == kGenerateDistance || property.id == kGenerateLineJoin);
        if (!eligible) continue;
        auto initial = animation_base_value(source.document, source.owner, property.id);
        if (kind == K::blend_geometry && property.id == kBlendIntermediateCount)
          initial = std::int64_t(source.document.find_blend(source.owner)->intermediate_count);
        if (initial) {
          auto label = std::string(property.label);
          if (property.id == kTransformPositionX) label = "Translation X";
          if (property.id == kTransformPositionY) label = "Translation Y";
          if (property.id == kTransformOriginX) label = "Pivot X";
          if (property.id == kTransformOriginY) label = "Pivot Y";
          if (kind == K::bend && property.id.starts_with("transform.")) label = "Cage " + label;
          auto choices = property.choices;
          if (property.id == kBendAxis) choices = std::string(bend_axis_name(BendAxis::horizontal)) + '|' + std::string(bend_axis_name(BendAxis::vertical));
          if (property.id == kBendMode) choices = std::string(bend_mode_name(BendMode::limited)) + '|' + std::string(bend_mode_name(BendMode::unlimited));
          if (property.id == kClonerDistribution)
            for (const auto mode : {ClonerDistribution::grid, ClonerDistribution::radial}) {
              if (!choices.empty()) choices += '|';
              choices += cloner_distribution_name(mode);
            }
          // Punch samples cutter travel, which graph geometry does not carry.
          if (property.id == kBooleanMode) choices = "union|difference|intersection|xor|compound";
          if (property.id == "trim.units") choices = "percentage|distance";
          if (property.id == kTrimDistribution) choices = "simultaneous|sequential";
          if (property.id == kResampleMode)
            for (const auto mode : {ResampleMode::adaptive, ResampleMode::uniform, ResampleMode::smooth_uniform}) {
              if (!choices.empty()) choices += '|';
              choices += resample_mode_name(mode);
            }
          if (property.id == kResampleInterpolation || property.id == kSubdivideInterpolation)
            for (const auto name : kCurveInterpolationNames) {
              if (!choices.empty()) choices += '|';
              choices += name;
            }
          if (property.id == kGenerateLineJoin)
            for (const auto join : {GenerateLineJoin::miter, GenerateLineJoin::round, GenerateLineJoin::bevel}) {
              if (!choices.empty()) choices += '|';
              choices += generate_line_join_name(join);
            }
          if (property.id == kSymmetryPattern)
            for (const auto pattern : {SymmetryPattern::repeat, SymmetryPattern::alternating}) {
              if (!choices.empty()) choices += '|';
              choices += symmetry_pattern_name(pattern);
            }
          source.type.properties.push_back({std::string(property.id), label, *initial,
              choices, property.minimum, property.maximum, property.step});
          if (property.id == kBendWidth || property.id == kBendHeight) source.type.properties.back().minimum = std::numeric_limits<double>::min();
          if (property.id == kBendStart || property.id == kBendEnd) {
            auto& spec = source.type.properties.back(); spec.minimum = 0; spec.maximum = 1; spec.step = .01;
          }
          if (property.id == kClonerDistribution) { source.type.properties.back().minimum = 0; source.type.properties.back().maximum = 1; }
          if (property.id.starts_with("automata.")) describe_graph_automata_property(source.type.properties.back());
          if (property.id == kBlendIntermediateCount) { source.type.properties.back().minimum = 0; source.type.properties.back().maximum = 998; }
          if (property.id == kRoundingRadius) source.type.properties.back().minimum = 0;
          if (property.id == kSymmetryAxes) {
            source.type.properties.back().minimum = 1;
            source.type.properties.back().maximum = 16;
          }
          if (property.id == kResampleTension || property.id == kSubdivideTension) {
            source.type.properties.back().minimum = 0;
            source.type.properties.back().maximum = 100;
          }
          if (property.id == "subdivide.divisions") {
            source.type.properties.back().minimum = 2;
            source.type.properties.back().maximum = 256;
          }
          if (property.id == kResampleSpacing || property.id == kResampleTolerance || property.id == kWeldDistance || property.id == kBridgeMaximumDistance || property.id == kCloseGapsDistance) {
            source.type.properties.back().minimum = .000001;
            source.type.properties.back().step = property.id == kResampleTolerance ? .1 : 1;
          }
          if (property.id == kBridgeCurvature) {
            source.type.properties.back().minimum = -1;
            source.type.properties.back().maximum = 1;
            source.type.properties.back().step = .1;
          }
          if (kind == K::trim_curve) {
            auto& spec = source.type.properties.back();
            const auto& trim = source.document.find_generate_modifier(source.owner)->trim;
            visit_trim_number(trim, property.id, [&](const auto&, double low, double high) { spec.minimum = low; spec.maximum = high; });
            if (property.id == kTrimStart || property.id == kTrimEnd) { spec.minimum = 0; spec.maximum = 1; spec.step = .01; }
            if (property.id == kTrimOffset) { spec.minimum = -1000000; spec.maximum = 1000000; spec.step = .01; }
          }
        }
      }
      if (kind == K::cloner || kind == K::automata) order_graph_cloner_properties(source.type);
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
const std::vector<std::string>& native_property_names() {
  static const auto value = [] {
    std::vector<std::string> names;
    const auto add = [&](const NativeGraphNodeType* type) {
      if (type) for (const auto& property : type->properties) names.push_back(property.id);
    };
    for (const auto& source : sources()) add(&source.type);
    for (const auto& type : kGraphNodeTypes) add(graph_particle_type(type.kind));
    for (const auto& type : kGraphNodeTypes) add(graph_shader_type(type.kind));
    for (const auto& type : graph_field_types()) add(&type);
    for (const auto& type : graph_primitive_types()) add(&type);
    for (const auto& type : graph_modifier_types()) add(&type);
    std::ranges::sort(names);
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
  }();
  return value;
}
bool apply_values(Document& document, const Source& source, const std::vector<AnimationValue>& values) {
  if (values.size() != source.type.properties.size()) return false;
  for (std::size_t i = 0; i < values.size(); ++i) {
    const auto& field = source.type.properties[i];
    if (values[i].index() != field.initial.index() || !finite_animation_value(values[i])) return false;
    if (const auto* number = std::get_if<double>(&values[i]); number && (*number < field.minimum || *number > field.maximum)) return false;
    if (const auto* number = std::get_if<std::int64_t>(&values[i]); number && (*number < field.minimum || *number > field.maximum)) return false;
    if (source.kind == K::cloner || source.kind == K::automata || source.kind == K::blend_geometry || source.kind == K::bounds ||
        source.kind == K::set_appearance) continue;
    if (source.kind == K::expand_stroke) {
      if (!apply_stroke_animation(document, {{}, source.owner, stroke_animation_property(source.stroke, field.id), values[i]})) return false;
    } else if (!apply_graph_property_sample(document, {{}, source.owner, field.id, values[i]})) return false;
  }
  if (source.kind == K::blend_geometry) apply_graph_blend_values(*document.mutable_find<BlendIntent>(source.owner), source.type, values);
  return (source.kind != K::cloner && source.kind != K::automata) ||
      apply_graph_cloner_values(document, source.owner, source.type, values);
}
std::string geometry_socket(std::size_t port) { return "geometry." + std::to_string(port); }
}
std::shared_ptr<const NativeGraphNodeType> graph_native_type(const PropertyGraphNode& node) {
  // Built-in schemas have static lifetime. An empty-owner alias exposes them
  // through the same handle without allocating a control block or deleting them.
  const auto borrowed = [](const NativeGraphNodeType* type) {
    return std::shared_ptr<const NativeGraphNodeType>{std::shared_ptr<const NativeGraphNodeType>{}, type};
  };
  if (graph_is_particle(node.kind)) return borrowed(graph_particle_type(node.kind));
  if (graph_is_shader(node.kind)) return borrowed(graph_shader_type(node.kind));
  if (node.kind == K::field) return borrowed(graph_field_type(node.native_type));
  if (node.kind == K::primitive) return borrowed(graph_primitive_type(node.native_type));
  if (node.kind == K::modifier) return borrowed(graph_modifier_type(node.native_type));
  if (graph_is_list(node.kind)) return graph_list_type(node);
  const auto* source = source_for(node.native_type);
  return borrowed(source && source->kind == node.kind ? &source->type : nullptr);
}
bool configure_graph_native(PropertyGraphNode& node, std::string_view id) {
  if (configure_graph_particle(node, id)) return true;
  if (configure_graph_shader(node, id)) return true;
  if (id.starts_with("field.")) return configure_graph_field(node, id);
  if (id.starts_with("modifier.")) return configure_graph_modifier(node, id);
  if (id == kGraphFieldListType) return configure_graph_list(node, K::field_list);
  if (id == kGraphEffectorListType) return configure_graph_list(node, K::effector_list);
  const auto* source = source_for(id);
  if (!source) return configure_graph_primitive(node, id);
  node.kind = source->kind; node.native_type = id;
  node.native_values.clear(); node.input_properties.clear(); node.input_outputs.clear();
  for (auto& profile : node.trim_profiles) profile = node.kind == K::trim_curve ? default_trim_profile() : std::vector<SplineProfilePoint>{};
  node.shape_profile = node.kind == K::blend_geometry ? default_blend_profile() : std::vector<SplineProfilePoint>{};
  for (std::size_t port = 0; port < graph_geometry_input_count(node.kind); ++port)
    node.input_properties.push_back(geometry_socket(port));
  if (node.kind == K::cloner || node.kind == K::automata) node.input_properties.push_back(std::string(kGraphClonerEffectors));
  if (node.kind == K::set_appearance)
    for (const auto& socket : kGraphSetAppearanceSockets) node.input_properties.push_back(std::string(socket.id));
  for (const auto& field : source->type.properties) {
    node.input_properties.push_back(field.id); node.native_values.push_back(field.initial);
  }
  node.inputs.assign(std::max(std::size_t{5}, node.input_properties.size()), {});
  return true;
}
bool valid_graph_native(const PropertyGraphNode& node) {
  if (graph_is_particle(node.kind)) return valid_graph_particle(node);
  if (graph_is_shader(node.kind)) return valid_graph_shader(node);
  if (node.kind == K::field) return valid_graph_field(node);
  if (node.kind == K::blend_geometry ? !valid_trim_profile(node.shape_profile, 1.) : !node.shape_profile.empty()) return false;
  for (std::size_t i = 0; i < node.trim_profiles.size(); ++i)
    if (node.kind == K::trim_curve ? !valid_trim_profile(node.trim_profiles[i], i ? 1. : kMaximumTrimsPerIteration) : !node.trim_profiles[i].empty()) return false;
  if (node.kind == K::primitive) return valid_graph_primitive(node);
  if (node.kind == K::modifier) return valid_graph_modifier(node);
  if (graph_is_list(node.kind)) return valid_graph_list(node);
  const auto type = graph_native_type(node);
  const auto geometry = graph_geometry_input_count(node.kind), count = graph_native_input_count(node);
  const auto settings = type ? count + type->properties.size() : 0;
  if (!type || node.input_properties.size() < settings) return false;
  for (std::size_t port = 0; port < settings; ++port)
    if (node.input_properties[port] != (port < geometry ? geometry_socket(port) :
        port < count ? std::string(node.kind == K::set_appearance ? graph_set_appearance_socket(node.kind, port)->id
                                                                  : kGraphClonerEffectors) :
        type->properties[port - count].id)) return false;
  const auto& source = *source_for(node.native_type); auto document = source.document;
  // A Bend node's Field sockets follow its settings (MAT-012); other kinds have none.
  return apply_values(document, source, node.native_values) && graph_node_field_sockets_valid(node, settings);
}
bool valid_graph_native_value(const PropertyGraphNode& node, std::string_view field, const AnimationValue& value) {
  if (graph_is_particle(node.kind)) return valid_graph_particle_value(node, field, value);
  if (graph_is_shader(node.kind)) return valid_graph_shader_value(node, field, value);
  if (node.kind == K::field) return valid_graph_field_value(node, field, value);
  if (node.kind == K::primitive) return valid_graph_primitive_value(node, field, value);
  if (node.kind == K::modifier) return valid_graph_modifier_value(node, field, value);
  if (graph_is_list(node.kind)) return valid_graph_list_value(node, field, value);
  if (!graph_native_type(node)) return false;
  const auto index = graph_native_property_index(node, field);
  if (index >= node.native_values.size()) return false;
  const auto& source = *source_for(node.native_type); auto document = source.document;
  auto values = node.native_values; values[index] = value;
  return apply_values(document, source, values);
}
std::vector<bool> graph_native_visible_properties(const PropertyGraphNode& node) {
  if (node.kind == K::field) return graph_field_visible_properties(node);
  if (node.kind == K::primitive) return graph_primitive_visible_properties(node);
  if (node.kind == K::modifier) return graph_modifier_visible_properties(node);
  if (graph_is_list(node.kind)) return graph_list_visible_properties(node);
  const auto type = graph_native_type(node);
  if (!type) return {};
  std::vector<bool> visible(type->properties.size(), true);
  if (node.kind == K::bounds) {
    const bool linked = std::get<bool>(node.native_values[graph_native_property_index(node, kGraphBoundsLinkedMargins)]);
    for (std::size_t i = 0; i < type->properties.size(); ++i)
      if (type->properties[i].id != kGraphBoundsLinkedMargins && type->properties[i].id != kGraphBoundsTop) visible[i] = !linked;
  }
  if (graph_shader_texture(node.kind)) {
    // Settings that only one projection or timing reads (shader-graph.md 5.5).
    const auto choice = [&](std::string_view id) {
      const auto* value = graph_shader_value(node, id);
      const auto* text = value ? std::get_if<std::string>(value) : nullptr;
      return text ? std::string_view(*text) : std::string_view{};
    };
    const auto projection = choice(kShaderProjection);
    const auto timing = choice(kShaderTiming);
    for (std::size_t i = 0; i < type->properties.size(); ++i) {
      const auto& id = type->properties[i].id;
      if (id == "shader.uv_set") visible[i] = projection == "uv";
      if (id == "shader.blend") visible[i] = projection == "triplanar";
      if (id == kShaderRangeEnd) visible[i] = timing == "range";
      if (id == kShaderFrameRate) visible[i] = timing == "time";
    }
  }
  if (node.kind == K::shader_mapping) {
    // Vector and Normal ignore Location, as in Blender (shader-graph.md 5.5).
    const auto* value = graph_shader_value(node, "shader.mapping_type");
    const auto* type_name = value ? std::get_if<std::string>(value) : nullptr;
    const bool located = !type_name || (*type_name != "vector" && *type_name != "normal");
    for (std::size_t i = 0; i < type->properties.size(); ++i)
      if (type->properties[i].id.starts_with("shader.mapping_location_")) visible[i] = located;
  }
  if (node.kind == K::bend) {
    const auto mode = graph_native_property_index(node, kBendMode);
    const bool limited = std::get<std::string>(node.native_values[mode]) == bend_mode_name(BendMode::limited);
    for (std::size_t i = 0; i < type->properties.size(); ++i)
      if (type->properties[i].id == kBendStart || type->properties[i].id == kBendEnd) visible[i] = limited;
  }
  if (node.kind == K::cloner || node.kind == K::automata) {
    const auto& source = *source_for(node.native_type); auto document = source.document;
    if (apply_values(document, source, node.native_values)) {
      const auto& intent = *document.find_generate_modifier(source.owner);
      for (std::size_t i = 0; i < type->properties.size(); ++i)
        visible[i] = point_generation_property_eligible(intent, type->properties[i].id) &&
            (node.kind != K::automata || generate_property_eligible(intent, type->properties[i].id)) &&
            point_generation_layout_property_visible(intent, type->properties[i].id) &&
            (type->properties[i].id != kClonerRadialRadiusY || !intent.cloner_radial_linked_radii);
    }
  }
  if (node.kind == K::boolean_geometry) {
    const auto& source = *source_for(node.native_type); auto document = source.document;
    if (apply_values(document, source, node.native_values))
      for (std::size_t i = 0; i < type->properties.size(); ++i)
        if (type->properties[i].id == kBooleanCompoundWindingRule)
          visible[i] = document.find_boolean(source.owner)->mode == BooleanMode::compound;
  }
  if (node.kind == K::trim_curve) {
    const auto& source = *source_for(node.native_type); auto document = source.document;
    if (apply_values(document, source, node.native_values)) {
      const bool distance = document.find_generate_modifier(source.owner)->trim.units == TrimUnits::distance;
      for (std::size_t i = 0; i < type->properties.size(); ++i) {
        const auto& id = type->properties[i].id;
        if (id.starts_with("trim.distance_")) visible[i] = distance;
        if (id == kTrimStart || id == kTrimEnd || id == kTrimOffset || id == "trim.speed") visible[i] = !distance;
      }
    }
  }
  return visible;
}
std::optional<GraphNativeSource> configured_graph_native_source(const PropertyGraphNode& node,
    const std::vector<AnimationValue>& settings) {
  if (node.kind == K::modifier) return configured_graph_modifier(node, settings);
  if (graph_is_list(node.kind)) return std::nullopt;
  const auto* source = source_for(node.native_type);
  if (!source) return std::nullopt;
  GraphNativeSource result{source->document, source->owner, source->stroke, &source->type};
  if (!apply_values(result.document, *source, settings)) return std::nullopt;
  return result;
}
std::optional<std::uint32_t> graph_native_property_name_index(std::string_view name) noexcept {
  const auto& names = native_property_names();
  const auto at = std::ranges::lower_bound(names, name);
  if (at == names.end() || *at != name) return std::nullopt;
  return static_cast<std::uint32_t>(at - names.begin());
}
std::string_view graph_native_property_name(std::uint32_t index) noexcept {
  const auto& names = native_property_names();
  return index < names.size() ? std::string_view{names[index]} : std::string_view{};
}
}
