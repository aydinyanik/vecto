#include "setup_mapping.hpp"
#include "vecto/core/graph_profiles.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <istream>
#include <ostream>
#include <stdexcept>
#include "vecto/core/property_graph_node_kind.hpp"
namespace vecto::application {
void validate_setup_mapping(const SetupWidget& widget, std::size_t index, core::AnimationValueType target) {
  const SetupMapping mapping = index < widget.mappings.size() ? widget.mappings[index] : SetupMapping{};
  if (mapping.mode == SetupMappingMode::direct) return;
  const auto fail = [] { throw std::invalid_argument("Mapping needs a numeric target, valid ranges and a matching source control"); };
  if (static_cast<unsigned>(mapping.mode) > static_cast<unsigned>(SetupMappingMode::per_option) || target != core::AnimationValueType::number) fail();
  if (mapping.mode == SetupMappingMode::per_option) {
    if (widget.property.type != core::CustomPropertyType::choice || mapping.options.size() != widget.property.options.size() ||
        mapping.options.empty() || !std::ranges::all_of(mapping.options, [](double n) { return std::isfinite(n); })) fail();
  } else {
    if (widget.property.type != core::CustomPropertyType::number && widget.property.type != core::CustomPropertyType::boolean) fail();
    if (!std::isfinite(mapping.input_min) || !std::isfinite(mapping.input_max) || mapping.input_min == mapping.input_max ||
        !std::isfinite(mapping.output_min) || !std::isfinite(mapping.output_max)) fail();
    if (mapping.mode == SetupMappingMode::curve && !core::valid_trim_profile(mapping.curve, 1.)) fail();
  }
}
void apply_setup_mapping(const core::Document& document, core::NodeGraphTag& tag, const core::Uuid& curve_id, const core::Uuid& read_id,
                         const core::Uuid& source, const SetupWidget& widget, const SetupMapping& mapping) {
  if (mapping.mode == SetupMappingMode::direct) return;
  auto curve = std::ranges::find(tag.nodes, curve_id, &core::PropertyGraphNode::id);
  if (curve == tag.nodes.end()) throw std::invalid_argument("Mapping requires a Curve Map link");
  if (mapping.mode != SetupMappingMode::per_option) {
    curve->input_values[1] = mapping.input_min; curve->input_values[2] = mapping.input_max;
    curve->input_values[3] = mapping.output_min; curve->input_values[4] = mapping.output_max;
    if (mapping.mode == SetupMappingMode::curve) curve->shape_profile = mapping.curve;
    return;
  }
  using K = core::PropertyGraphNodeKind;
  auto read = std::ranges::find(tag.nodes, read_id, &core::PropertyGraphNode::id);
  if (read == tag.nodes.end()) throw std::invalid_argument("Mapping requires a source Read node");
  read->reference = {true, source, {}};
  read->scope.clear();
  core::configure_graph_properties(document, source, *read);
  const auto make = [](K kind) {
    core::PropertyGraphNode node; node.id = core::make_uuid_v7(); node.kind = kind;
    node.input_values = core::graph_input_defaults(kind); node.input_outputs.resize(node.inputs.size());
    return node;
  };
  auto fallback = make(K::number); fallback.number = 0.;
  core::Uuid previous = fallback.id;
  std::vector<core::PropertyGraphNode> nodes{fallback};
  for (std::size_t i = 0; i < mapping.options.size(); ++i) {
    auto option = make(K::string); option.string_values[0] = widget.property.options[i];
    auto equal = make(K::equal); equal.inputs[0] = read_id;
    equal.input_outputs[0] = core::custom_property_address(widget.property); equal.inputs[1] = option.id;
    auto ordinal = make(K::number); ordinal.number = double(i);
    auto select = make(K::select); select.inputs[0] = equal.id; select.inputs[1] = ordinal.id; select.inputs[2] = previous;
    previous = select.id;
    nodes.push_back(std::move(option)); nodes.push_back(std::move(equal)); nodes.push_back(std::move(ordinal)); nodes.push_back(std::move(select));
  }
  curve->inputs[0] = previous; curve->input_outputs[0].clear();
  const auto [low, high] = std::minmax_element(mapping.options.begin(), mapping.options.end());
  curve->input_values[1] = 0.; curve->input_values[2] = double(std::max(std::size_t{2}, mapping.options.size()) - 1);
  curve->input_values[3] = *low; curve->input_values[4] = *high;
  curve->shape_profile.clear();
  for (std::size_t i = 0; i < mapping.options.size(); ++i)
    curve->shape_profile.push_back({core::make_uuid_v7(), double(i) / curve->input_values[2],
        *high == *low ? 0. : (mapping.options[i] - *low) / (*high - *low), {}, {}, false});
  if (curve->shape_profile.size() == 1) curve->shape_profile.push_back({core::make_uuid_v7(), 1., 0., {}, {}, false});
  tag.nodes.insert(tag.nodes.end(), nodes.begin(), nodes.end());
}
void write_setup_mapping(std::ostream& out, const SetupMapping& m) {
  out << ' ' << int(m.mode) << ' ' << m.input_min << ' ' << m.input_max << ' ' << m.output_min << ' ' << m.output_max << ' ' << m.curve.size();
  for (const auto& p : m.curve) out << ' ' << std::quoted(p.id.text()) << ' ' << p.position << ' ' << p.value << ' ' << p.in_handle.x << ' ' << p.in_handle.y << ' ' << p.out_handle.x << ' ' << p.out_handle.y << ' ' << int(p.tangents_linked);
  out << ' ' << m.options.size(); for (double option : m.options) out << ' ' << option;
}
SetupMapping read_setup_mapping(std::istream& in) {
  const auto fail = [] { return std::runtime_error("Invalid setup mapping"); };
  SetupMapping m; int mode{}; std::size_t count{};
  if (!(in >> mode >> m.input_min >> m.input_max >> m.output_min >> m.output_max >> count) || mode < 0 || mode > 3 || count > 256) throw fail();
  m.mode = static_cast<SetupMappingMode>(mode);
  for (std::size_t i = 0; i < count; ++i) {
    core::SplineProfilePoint p; std::string id; int linked{};
    if (!(in >> std::quoted(id) >> p.position >> p.value >> p.in_handle.x >> p.in_handle.y >> p.out_handle.x >> p.out_handle.y >> linked) || !core::is_uuid_v7(id) || (linked != 0 && linked != 1)) throw fail();
    p.id = core::Uuid{id}; p.tangents_linked = linked != 0; m.curve.push_back(p);
  }
  if (!(in >> count) || count > 256) throw fail();
  for (std::size_t i = 0; i < count; ++i) { double value{}; if (!(in >> value) || !std::isfinite(value)) throw fail(); m.options.push_back(value); }
  return m;
}
}
