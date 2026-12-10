#include "node_graph_noise_rows.hpp"
#include "vecto/core/noise_animation.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
namespace {
struct Field { std::string_view name, label; double low, high; int decimals; std::string_view group; };
constexpr double kHuge = 1000000;
constexpr Field kFields[]{
  {"family", "Family", 0, 0, 0, "Signal"}, {"seed", "Seed", -2147483648., 2147483647., 0, "Signal"},
  {"frequency", "Scale", 1 / core::kScalarNoiseMaxFrequency, 100, 6, "Signal"}, {"octaves", "Octaves", 1, 8, 0, "Signal"},
  {"roughness", "Roughness", 0, 1, 3, "Signal"}, {"contrast", "Contrast", 0, 4, 2, "Signal"},
  {"cellular_output", "Output", 0, 0, 0, "Signal"}, {"cellular_metric", "Metric", 0, 0, 0, "Signal"},
  {"minkowski_exponent", "Power", 1, 8, 2, "Signal"}, {"cellular_smoothness", "Smooth", 0, 1, 3, "Signal"},
  {"gabor_bandwidth", "Bandwidth", .1, 1, 3, "Signal"}, {"gabor_frequency", "Frequency", 0, 16, 3, "Signal"},
  {"gabor_anisotropy", "Anisotropy", 1, 8, 3, "Signal"}, {"gabor_angle", "Angle", -kHuge, kHuge, 2, "Signal"},
  {"phasor_normalization", "Normalization", 0, 1, 3, "Signal"}, {"phasor_phase", "Phase Offset", -kHuge, kHuge, 3, "Signal"},
  {"box_softness", "Softness", 0, 1, 3, "Signal"}, {"ripple_spacing", "Ring Spacing", .05, 4, 3, "Signal"},
  {"ripple_damping", "Damping", 0, 8, 3, "Signal"}, {"ripple_phase", "Phase", -kHuge, kHuge, 3, "Signal"},
  {"spot_density", "Density", 0, 1, 3, "Signal"}, {"spot_radius", "Spot Size", .01, 1, 3, "Signal"},
  {"spot_softness", "Softness", 0, 1, 3, "Signal"}, {"scratch_width", "Width", .001, 1, 3, "Signal"},
  {"scratch_waviness", "Waviness", 0, 2, 3, "Signal"}, {"scratch_density", "Density", 0, 1, 3, "Signal"},
  {"stone_distortion", "Distortion", 0, 2, 3, "Signal"}, {"wave_frequency", "Wave Frequency", 0, 16, 3, "Signal"},
  {"wave_frequency_variation", "Variation", 0, 1, 3, "Signal"}, {"wave_angle", "Angle", -kHuge, kHuge, 2, "Signal"},
  {"wave_angle_variation", "Angle Variation", 0, 1, 3, "Signal"}, {"wave_phase", "Phase", -kHuge, kHuge, 3, "Signal"},
  {"offset_x", "Offset X", -kHuge, kHuge, 3, "Mapping"}, {"offset_y", "Offset Y", -kHuge, kHuge, 3, "Mapping"},
  {"scale_x", "Scale X", 1, 10000, 2, "Mapping"}, {"scale_y", "Scale Y", 1, 10000, 2, "Mapping"},
  {"rotation", "Rotation", -kHuge, kHuge, 2, "Mapping"},
  {"mapping", "Mapping", 0, 0, 0, "Mapping"},
  {"use_w", "3D Noise", 0, 0, 0, "Evolution"}, {"w", "Evolution", -kHuge, kHuge, 3, "Evolution"},
  {"speed", "Speed", -kHuge, kHuge, 3, "Evolution"},
};
template <class E> std::string enum_choices(std::size_t count) {
  std::string result;
  for (std::size_t i = 0; i < count; ++i)
    result += (i ? "|" : "") + std::string(core::noise_animation_enum_name(static_cast<E>(i)));
  return result;
}
std::string choices(std::string_view field) {
  if (field == "family") return enum_choices<core::ScalarNoiseFamily>(17);
  if (field == "cellular_output") return enum_choices<core::ScalarNoiseCellularOutput>(7);
  if (field == "cellular_metric") return enum_choices<core::ScalarNoiseCellularMetric>(4);
  if (field == "mapping") return enum_choices<core::ScalarNoiseMapping>(3);
  return {};
}
std::string_view field_name(std::string_view property) {
  return property.starts_with("noise.") ? property.substr(6) : std::string_view{};
}
core::NativeGraphProperty spec(const Field& field) {
  const std::string name(field.name);
  // Degrees (Rotation) step by whole units. Scale X/Y show their percent as a factor.
  const bool factor = core::graph_noise_factor_field(name);
  const double display = factor ? 1 / core::kGraphNoiseFactorPercent : 1;
  core::NativeGraphProperty result{"noise." + name, std::string(field.label), {}, choices(field.name),
      field.low * display, field.high * display,
      factor ? .01 : name == "rotation" || !field.decimals ? 1 : field.decimals > 3 ? .001 : .01};
  core::ScalarNoiseSettings defaults;
  core::visit_noise_animation_field(defaults, name, [&](const auto& member, double, double) {
    result.initial = core::noise_animation_value(member); return true;
  });
  result.initial = node_graph_noise_display(result.id, result.initial);
  return result;
}
NodeGraphNoiseRow group(std::string path, std::string label, std::string parent, int depth, const NodeGraphPropertyView& view) {
  NodeGraphNoiseRow row{NodeGraphNoiseRow::Kind::group, {std::string(kNodeGraphNoiseGroupPrefix) + path, std::move(label), {}}};
  row.group = std::move(parent); row.depth = depth; row.expanded = node_graph_noise_group_expanded(view, path);
  return row;
}
std::optional<std::size_t> socket(std::string_view name) {
  const auto port = core::graph_noise_input_port(name);
  return port < core::kGraphNoiseInputCount ? std::optional{port} : std::nullopt;
}
// The 2D Mapping settings a Material graph Noise replaces with its 3D Offset, Rotation and Scale.
bool planar_mapping(std::string_view field) {
  return field == "offset_x" || field == "offset_y" || field == "scale_x" || field == "scale_y" || field == "rotation";
}
// A Material graph Noise's 3D Mapping rows (graph.<tag>.<node>.noise_offset.x ...), without the
// rows of a vector whose socket is wired.
void transform_rows(std::vector<NodeGraphNoiseRow>& rows, const core::PropertyGraphNode& node, const std::string& path,
    int depth, bool open) {
  constexpr std::string_view kLabels[]{"Offset", "Rotation", "Scale"};
  const core::GraphNoiseTransform defaults;
  const std::array<const std::array<double, 3>*, 3> initial{&defaults.offset, &defaults.rotation, &defaults.scale};
  for (std::size_t vector = 0; vector < std::size(core::kGraphNoiseTransformFields); ++vector) {
    if (core::graph_input(node, vector + 1)) continue;
    const bool scale = vector == 2;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const char component = "xyz"[axis];
      NodeGraphNoiseRow row{NodeGraphNoiseRow::Kind::field,
          {std::string(core::kGraphNoiseTransformFields[vector]) + "." + component,
           std::string(kLabels[vector]) + " " + char(component - 'a' + 'A'), (*initial[vector])[axis]}};
      row.spec.minimum = scale ? core::kGraphNoiseScaleMinimum : -kHuge;
      row.spec.maximum = scale ? core::kGraphNoiseScaleMaximum : kHuge;
      // Degrees (Rotation) step by whole units; Offset and the Scale factor by hundredths.
      row.spec.step = vector == 1 ? 1 : .01;
      row.group = path; row.depth = depth + 1; row.shown = open;
      rows.push_back(std::move(row));
    }
  }
}
// Appends the Signal/Mapping/Evolution groups. A Material graph Noise (`material`) shows its 3D
// Mapping in place of the 2D Offset, Scale X/Y and Rotation.
void signal_groups(std::vector<NodeGraphNoiseRow>& rows, const core::ScalarNoiseSettings& signal, std::string_view parent,
    int depth, const NodeGraphPropertyView& view, bool shown, const core::PropertyGraphNode* material = nullptr) {
  for (const std::string_view name : {"Signal", "Mapping", "Evolution"}) {
    const auto path = parent.empty() ? std::string(name) : std::string(parent) + "/" + std::string(name);
    rows.push_back(group(path, std::string(name), std::string(parent), depth, view));
    rows.back().shown = shown;
    const bool open = shown && rows.back().expanded;
    for (const auto& field : kFields) {
      if (field.group != name || !core::scalar_noise_signal_uses(signal, field.name)) continue;
      if (material && planar_mapping(field.name)) {
        if (field.name == "offset_x") transform_rows(rows, *material, path, depth, open);
        continue;
      }
      NodeGraphNoiseRow row{NodeGraphNoiseRow::Kind::field, spec(field)};
      row.port = socket(row.spec.id.substr(6)); row.group = path; row.depth = depth + 1; row.shown = open;
      rows.push_back(std::move(row));
    }
  }
}
void signal_settings(std::vector<NodeGraphNoiseSetting>& settings, const core::ScalarNoiseSettings& signal,
                     std::string_view parent) {
  for (const std::string_view name : {"Signal", "Mapping", "Evolution"}) {
    const auto path = parent.empty() ? std::string(name) : std::string(parent) + "/" + std::string(name);
    for (const auto& field : kFields) {
      if (field.group != name || !core::scalar_noise_signal_uses(signal, field.name)) continue;
      settings.push_back({spec(field), path});
    }
  }
}
}  // namespace

std::vector<NodeGraphNoiseSetting> node_graph_noise_settings(const core::ScalarNoiseSettings& noise) {
  std::vector<NodeGraphNoiseSetting> settings;
  signal_settings(settings, noise, {});
  return settings;
}

bool node_graph_noise_group_expanded(const NodeGraphPropertyView& view, std::string_view path) {
  const std::string key(path);
  if (view.temporary.contains(key)) return true;
  if (const auto at = view.expanded.find(key); at != view.expanded.end()) return at->second;
  // An FX card opens only its first section on a new node (MAT-010b).
  return path == "Signal" || path.starts_with("item:") || path.starts_with("fx:0:");
}
NodeGraphPropertyView node_graph_noise_toggle(NodeGraphPropertyView view, std::string_view path) {
  const std::string key(path);
  const bool temporary = view.temporary.erase(key) > 0;
  view.expanded[key] = temporary || !node_graph_noise_group_expanded(view, path);
  return view;
}
std::vector<NodeGraphNoiseRow> node_graph_noise_rows(const core::PropertyGraphNode& node, const NodeGraphPropertyView& view,
    bool material) {
  std::vector<NodeGraphNoiseRow> rows;
  rows.push_back({NodeGraphNoiseRow::Kind::field, {"noise_output", "Output", std::string("scalar"), "scalar|vector2|vector3"}});
  rows.push_back({NodeGraphNoiseRow::Kind::field, {"noise_normalize", "Normalize", false}});
  if (material) {
    // The shading point unless a coordinate is wired, then the 3D Offset, Rotation and Scale
    // sockets, whose unwired values are the Mapping rows. The 2D Sample and Domain sockets are unused.
    // An unwired Position reads the coordinate the Mapping setting names.
    constexpr std::string_view kPositions[]{"Object Space", "Canvas", "Object Bounds"};
    const auto position = kPositions[static_cast<std::size_t>(node.noise.mapping)];
    for (std::size_t port = 0; port < kNodeGraphMaterialNoiseVectorPorts; ++port) {
      rows.push_back({NodeGraphNoiseRow::Kind::linked, {std::string(kNodeGraphNoiseLinkedPrefix) + std::to_string(port),
          std::string(node_graph_material_noise_socket_label(port)), std::string(port ? "Mapping" : position)}});
      rows.back().port = port;
    }
  }
  const auto top = rows.size();
  if (!material) rows.push_back(group("Sampling", "Sampling", {}, 0, view));
  const bool sampling = !material && rows.back().expanded;
  for (std::size_t port = 0; port < (material ? 0u : 4u); ++port) {
    NodeGraphNoiseRow row{NodeGraphNoiseRow::Kind::field, {"input." + std::to_string(port),
        std::string(core::graph_input_label(core::PropertyGraphNodeKind::noise, port)), port < 2 ? 0. : 100.}};
    row.spec.minimum = port < 2 ? -100000 : .001; row.spec.maximum = 100000;
    row.port = port; row.group = "Sampling"; row.depth = 1; row.shown = sampling; rows.push_back(std::move(row));
  }
  signal_groups(rows, node.noise, {}, 0, view, true, material ? &node : nullptr);
  rows.push_back(group("Remap", "Remap", {}, 0, view));
  NodeGraphNoiseRow remap{NodeGraphNoiseRow::Kind::remap, {std::string(kNodeGraphNoiseRemap), "Remap", {}}};
  remap.group = "Remap"; remap.depth = 1; remap.shown = rows.back().expanded; rows.push_back(std::move(remap));
  // Connected inputs remain individually reachable while their row is folded or hidden.
  std::vector<NodeGraphNoiseRow> linked;
  for (std::size_t port = material ? 4u : 0u; port < core::kGraphNoiseInputCount; ++port) {
    if (!core::graph_input(node, port) || std::ranges::any_of(rows, [&](const auto& row) { return row.shown && row.port == port; })) continue;
    const auto name = port < 4 ? std::string_view{} : core::graph_noise_input_field(port);
    std::string label(port < 4 ? core::graph_input_label(core::PropertyGraphNodeKind::noise, port) : name);
    for (const auto& field : kFields) if (name == field.name) label = std::string(field.label);
    NodeGraphNoiseRow row{NodeGraphNoiseRow::Kind::linked, {std::string(kNodeGraphNoiseLinkedPrefix) + std::to_string(port), label, {}}};
    row.port = port; linked.push_back(std::move(row));
  }
  rows.insert(rows.begin() + std::ptrdiff_t(top), linked.begin(), linked.end());
  return rows;
}
NodeGraphPropertyView node_graph_noise_hover(NodeGraphPropertyView view,
    const std::vector<std::pair<std::string, QRectF>>& groups, std::optional<QPointF> point) {
  std::string hovered;
  // Include the socket gutter so a wire can open the group whose sockets it is about to reach.
  if (point) for (const auto& [path, bounds] : groups)
    if (bounds.adjusted(-20, 0, 6, 0).contains(*point) && path.size() > hovered.size() && (hovered.empty() || path.starts_with(hovered + "/")))
      hovered = path;
  std::erase_if(view.temporary, [&](const std::string& path) { return hovered.empty() || (hovered != path && !hovered.starts_with(path + "/")); });
  if (!hovered.empty() && !node_graph_noise_group_expanded(view, hovered)) view.temporary.insert(hovered);
  return view;
}
NodeGraphPropertyView node_graph_noise_preview(NodeGraphPropertyView view, std::optional<std::size_t> port) {
  view.temporary.clear();
  if (!port) return view;
  std::string path;
  if (*port < 4) path = "Sampling";
  else {
    const auto name = core::graph_noise_input_field(*port);
    std::string_view section = "Signal";
    for (const auto& field : kFields) if (field.name == name) section = field.group;
    path = std::string(section);
  }
  for (auto end = path.find('/'); ; end = path.find('/', end + 1)) {
    const auto ancestor = path.substr(0, end);
    if (!node_graph_noise_group_expanded(view, ancestor)) view.temporary.insert(ancestor);
    if (end == std::string::npos) break;
  }
  return view;
}
std::string_view node_graph_material_noise_socket_label(std::size_t port) {
  constexpr std::string_view kLabels[]{"Position", "Offset", "Rotation", "Scale"};
  return port < std::size(kLabels) ? kLabels[port] : std::string_view{};
}
QString node_graph_material_noise_socket_help(std::size_t port) {
  const auto label = node_graph_material_noise_socket_label(port);
  return label.empty() ? QString{} : QStringLiteral("NodeGraphMaterialNoise") + QString::fromUtf8(label.data(), qsizetype(label.size()));
}
std::optional<std::size_t> node_graph_material_noise_socket(std::string_view row) {
  if (!row.starts_with(kNodeGraphNoiseLinkedPrefix) || row.size() != kNodeGraphNoiseLinkedPrefix.size() + 1) return std::nullopt;
  const auto port = std::size_t(row.back() - '0');
  return row.back() >= '0' && port < kNodeGraphMaterialNoiseVectorPorts ? std::optional{port} : std::nullopt;
}
bool node_graph_noise_reciprocal(std::string_view property) {
  return property == "noise.frequency";
}
bool node_graph_noise_factor(std::string_view property) {
  return core::graph_noise_factor_field(field_name(property));
}
core::AnimationValue node_graph_noise_display(std::string_view property, core::AnimationValue value) {
  if (const auto* frequency = std::get_if<double>(&value); frequency && node_graph_noise_reciprocal(property))
    return 1. / std::max(*frequency, .01);
  if (const auto* percent = std::get_if<double>(&value); percent && node_graph_noise_factor(property))
    return *percent / core::kGraphNoiseFactorPercent;
  return value;
}
core::AnimationValue node_graph_noise_canonical(std::string_view property, core::AnimationValue value) {
  if (const auto* scale = std::get_if<double>(&value); scale && node_graph_noise_reciprocal(property))
    return 1. / std::max(*scale, 1 / core::kScalarNoiseMaxFrequency);
  if (const auto* factor = std::get_if<double>(&value); factor && node_graph_noise_factor(property))
    return *factor * core::kGraphNoiseFactorPercent;
  return value;
}
std::optional<QStringList> node_graph_noise_choice_labels(std::string_view property) {
  // A Noise Field node's scalar_noise.* settings share the Noise node's labels.
  const auto name = property.starts_with("scalar_noise.") ? core::node_noise_animation_field(property) : field_name(property);
  const auto base = name;
  if (base == "family") return QStringList{"Smooth FBM", "Perlin", "Simplex", "Gabor", "Turbulence", "Ridged", "Curl Flow", "Cellular",
      "Phasor", "White", "Box", "Spot / Sparse", "Ripple", "Scratches", "Paper", "Stone", "Wave"};
  if (base == "cellular_output") return QStringList{"F1", "F2", QString::fromUtf8("F2 \u2212 F1"), "Smooth F1", "Cell Value",
      "Distance to Edge", "N-Sphere Radius"};
  if (base == "cellular_metric") return QStringList{"Euclidean", "Manhattan", "Chebyshev", "Minkowski"};
  if (base == "mapping") return QStringList{"Object Space", "Canvas", "Object Bounds"};
  if (property == "noise_output") return QStringList{"Scalar", "Vector2D", "Vector3D"};
  return {};
}
std::optional<core::ScalarNoiseProperties> node_graph_noise_patch(std::string_view property, const core::AnimationValue& value) {
  const auto name = field_name(property);
  if (name.empty()) return {};
  auto canonical = node_graph_noise_canonical(property, value);
  core::ScalarNoiseSettings settings;
  if (!core::apply_noise_animation_value(settings, name, canonical)) {
    const auto* real = std::get_if<double>(&canonical);
    if (!real || !std::isfinite(*real) || !core::apply_noise_animation_value(settings, name, std::int64_t(std::llround(*real)))) return {};
  }
  core::ScalarNoiseProperties patch;
#define NOISE_FIELD(MEMBER, LOW, HIGH) if (name == #MEMBER) { patch.MEMBER = settings.MEMBER; return patch; }
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  return {};
}
}
