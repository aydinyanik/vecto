#include <algorithm>
#include "vecto/core/graph_shader.hpp"
#include "node_graph_port_types.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/graph_elements.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

QString graph_property_socket_type(std::span<const core::GraphWriteProperty> specs, std::string_view socket) {
  const auto at = core::graph_socket_property(specs, socket);
  return !at ? "Unavailable" : QString::fromUtf8(core::graph_property_type(*at).data());
}

QString graph_output_type(const core::PropertyGraphNode& node,
    std::span<const core::GraphWriteProperty> specs, std::string_view socket,
    const std::optional<core::GraphValue>& inspected) {
  using K = core::PropertyGraphNodeKind;
  if (core::fx_graph_node_kind(node.kind)) return "Image";
  if (core::graph_is_modeling(node.kind)) {
    for (const auto& spec : core::graph_modeling_sockets(node, true))
      if (spec.id.text() == socket) return QString::fromUtf8(core::graph_socket_type_name(spec.type).data());
    return "Unavailable";
  }
  if (core::graph_is_loop(node.kind) || node.kind == core::PropertyGraphNodeKind::geometry_property) {
    const auto outputs = core::graph_loop_sockets(node, true);
    for (const auto& spec : outputs) if (spec.id.text() == socket) return QString::fromUtf8(core::graph_socket_type_name(spec.type).data());
    return "Unavailable";
  }
  if (node.kind == K::set_point_position) return "Geometry";
  if (core::graph_has_target(node.kind)) return graph_property_socket_type(specs, socket);
  if (node.kind == K::field || node.kind == K::field_list) return "Field";
  if (node.kind == K::effector_list) return "Effectors";
  if (core::graph_is_particle(node.kind)) return QString::fromUtf8(core::graph_particle_output_type(node).data());
  if (core::graph_is_shader(node.kind)) {
    const auto type = core::graph_shader_output_type(node, socket);
    return type.empty() ? QStringLiteral("Unavailable") : QString::fromUtf8(type.data(), qsizetype(type.size()));
  }
  if (core::graph_is_native(node.kind)) return "Geometry";
  // Vector Math follows its inputs (a Vector3 input makes it 3D), so an evaluated result names its type.
  if (core::graph_is_vector_math(node.kind) && !inspected) return core::graph_vector_scalar_output(node.kind) ? "Number" : "Vec2D";
  if (node.kind == K::noise) return node.noise_output == core::GraphNoiseOutput::vector2 ? "Vec2D" :
      node.noise_output == core::GraphNoiseOutput::vector3 ? "Vector3" : "Number";
  if (inspected) {
    if (std::holds_alternative<core::GraphEffectorPtr>(*inspected)) return "Effectors";
    if (std::holds_alternative<core::GraphElementFieldPtr>(*inspected))
      return QString::fromUtf8(core::graph_socket_type_name(core::graph_element_type(*inspected)).data());
    if (const auto* field = std::get_if<core::GraphParticleFieldPtr>(&*inspected); field && *field)
      return (*field)->type == core::GraphParticleField::Type::vector3 ? "Vector3" : (*field)->type == core::GraphParticleField::Type::integer ? "Integer" : "Number";
    return std::array<QString, 12>{"Number", "Integer", "Boolean",
        node.kind == K::geometry_output ? "Enum" : "String", "Vec2D", "Color", "Geometry", "Field",
        "Vector3", "Particles", "Prototypes", "Number"}[inspected->index()];
  }
  switch (node.kind) {
    case K::primitive: case K::boolean_geometry: case K::combine_geometry:
    case K::expand_stroke: case K::path_offset: case K::trim_curve: case K::rounding: case K::resampler: case K::subdivide: case K::reverse_curve: case K::modifier: return "Geometry";
    case K::integer: case K::to_integer: case K::string_length: return "Integer";
    case K::string: case K::concatenate: case K::substring: case K::replace: case K::trim:
    case K::uppercase: case K::lowercase: case K::to_string: case K::format: return "String";
    case K::boolean: case K::logical_and: case K::logical_or: case K::logical_not:
    case K::equal: case K::less: case K::greater: case K::to_boolean: return "Boolean";
    case K::geometry_output: return "Enum";
    case K::vector2: return "Vec2D";
    case K::vector3: return "Vector3";
    case K::color: return "Color";
    default: return "Number";
  }
}

QString graph_input_type(const core::PropertyGraphNode& node, std::size_t port,
    std::span<const core::GraphWriteProperty> specs) {
  using K = core::PropertyGraphNodeKind;
  if (core::fx_graph_node_kind(node.kind)) {
    if (port < core::fx_graph_input_count(node.kind)) return "Image";
    // An FX node's Field socket (procedural-materials.md, MAT-012).
    if (!core::graph_fx_field_socket(node, port).empty()) return "Field";
    // A parameter a value wire drives.
    return core::fx_graph_parameter(node, port).empty() ? "Unavailable" : "Number / Integer / Boolean / Color / String / Enum";
  }
  if (core::graph_is_shader(node.kind)) {
    const auto type = core::graph_shader_input_type(node, port);
    return type.empty() ? QStringLiteral("Unavailable") : QString::fromUtf8(type.data(), qsizetype(type.size()));
  }
  if (core::graph_is_modeling(node.kind)) {
    if (node.kind == K::store_named_attribute && port == 4) return "Number / Integer / Boolean / Vec2D / Color";
    const auto inputs = core::graph_modeling_sockets(node, false);
    return port < inputs.size() ? QString::fromUtf8(core::graph_socket_type_name(inputs[port].type).data()) : "Unavailable";
  }
  if (core::graph_has_loop_controls(node.kind)) {
    const auto inputs = core::graph_loop_sockets(node, false);
    return port < inputs.size() ? QString::fromUtf8(core::graph_socket_type_name(inputs[port].type).data()) : "Unavailable";
  }
  if (core::graph_is_vector_math(node.kind)) return !core::graph_input_active(node.kind, port) ? "Unavailable" : port == 3 ? "Number" : "Vec2D / Vector3";
  if (node.kind == K::read_at_time) return "Number";
  if (node.kind == K::curve_map) return port == 0 ? "Number / Vec2D" : "Number";
  if (node.kind == K::roll_on_surface) return port == 0 ? "Geometry" : port == 1 ? "Vec2D" : "Number";
  if (node.kind == K::viewer) return "Field / Geometry / Particles / Prototypes / Color / Number / Integer / Boolean / Vec2D / Vector3 / String / Enum";
  if ((node.kind == K::field && port == 0) || (node.kind == K::sample_field && port == 5)) return "Field";
  if (node.kind == K::output_geometry) return "Geometry";
  if (node.kind == K::effector_list && port < core::graph_native_input_count(node)) return "Field";
  // A Primitive, Bend or deformer Modifier node's Field socket, added or not yet (MAT-012).
  const bool fielded = core::graph_node_takes_fields(node);
  if (fielded && !core::graph_fx_field_socket(node, port).empty()) return "Field";
  if (fielded && port >= node.input_properties.size()) {
    const auto sockets = core::graph_node_field_sockets(node);
    if (std::ranges::any_of(sockets, [&](const core::GraphFxFieldSocket& socket) { return socket.port == port; })) return "Field";
  }
  if ((node.kind == K::cloner || node.kind == K::automata) && port == 1 && core::graph_native_input_count(node) == 2) return "Effectors";
  if (const auto* socket = core::graph_set_appearance_socket(node.kind, port))
    return QString::fromUtf8(socket->type.data(), static_cast<qsizetype>(socket->type.size()));
  if (node.kind == K::output_particles) return "Particles";
  if (core::graph_is_particle(node.kind) && port < core::graph_native_input_count(node.kind))
    return QString::fromUtf8(core::graph_particle_input_type(node, port).data());
  // Image Trace reads an image back into geometry (procedural-materials.md 4.3).
  if (core::graph_modifier_image_input(node, port)) return "Image";
  if (port < core::graph_geometry_input_count(node)) return "Geometry";
  const auto property = port - core::graph_native_input_count(node);
  if (core::graph_is_native(node.kind) && property < node.native_values.size())
    return std::array<QString, 5>{"Number", "Integer", "Boolean", "String / Enum", "Color"}[node.native_values[property].index()];
  if (core::graph_has_reference(node.kind) && port < node.input_properties.size()) {
    const auto type = graph_property_socket_type(specs, node.input_properties[port]);
    return type == "String" ? "String / Enum" : type;
  }
  if (node.kind == K::noise && port >= 4)
    return std::array<QString, 6>{"Number", "Integer", "Boolean", "Enum", "Vec2D", "Color"}[core::graph_noise_input_value(node, port).index()];
  if (core::graph_boolean_input(node.kind, port)) return "Boolean";
  if (node.kind == K::to_string || (node.kind == K::format && port > 0)) return "String / Number / Integer / Boolean / Vec2D / Color / Enum";
  if (core::graph_string_input(node.kind, port)) return "String";
  if (node.kind == K::substring) return "Number / Integer";
  switch (node.kind) {
    case K::vector_x: case K::vector_y: return "Vec2D";
    case K::vector3_x: case K::vector3_y: case K::vector3_z: return "Vector3";
    case K::color_red: case K::color_green: case K::color_blue: case K::color_alpha: return "Color";
    case K::less: case K::greater: return "Number / Integer";
    case K::to_number: return "Integer / Boolean";
    default: return "Number"; // Unconnected polymorphic values have Number defaults.
  }
}

// Material graphs (shader-graph.md 5.1) also convert: a Number repeats into a vector or color,
// a Color gives its luminance, Vec2D, Vector3 and Color convert by component. Enum and
// Boolean settings take no wire there.
bool graph_port_accepts_shader(const QString& input, const QString& output) {
  if (output == "Unavailable" || input == "Enum" || input == "Boolean" || input == "Unavailable") return false;
  static const QStringList values{"Number", "Vec2D", "Vector3", "Color"};
  return values.contains(output) && std::ranges::any_of(input.split(" / "), [&](const QString& type) { return values.contains(type); });
}
bool graph_port_accepts(const QString& input, const QString& output) {
  const auto types = input.split(" / ");
  return output != "Unavailable" && (types.contains(output) ||
      (output == "Number" && types.contains("Vec2D")) || (output == "Vec2D" && types.contains("Number")));
}

std::vector<core::GraphSocketDefinition> node_graph_shader_output_sockets(core::PropertyGraphNodeKind kind) {
  using T = core::GraphSocketType;
  std::vector<core::GraphSocketDefinition> result;
  for (const auto& output : core::graph_shader_outputs(kind)) {
    core::GraphSocketDefinition socket;
    socket.id = core::Uuid{std::string(output.id)};
    socket.name = std::string(output.label);
    socket.type = output.type == "Color" ? T::color : output.type == "Vector3" ? T::vector3
        : output.type == "Vec2D" ? T::vector2 : T::number;
    result.push_back(std::move(socket));
  }
  return result;
}

namespace {
// The help entry describing a Material node's output sockets (docs/help/content/tooltips/shader-graph.json).
QString shader_outputs_help_id(core::PropertyGraphNodeKind kind) {
  using K = core::PropertyGraphNodeKind;
  switch (kind) {
    case K::shader_view_direction: return QStringLiteral("shader.view_direction.outputs");
    case K::shader_object_info: return QStringLiteral("shader.object_info.outputs");
    case K::shader_texture_coordinate: return QStringLiteral("shader.texture_coordinate.outputs");
    case K::shader_particle_info: return QStringLiteral("shader.particle_info.outputs");
    case K::shader_clone_info: return QStringLiteral("shader.clone_info.outputs");
    case K::shader_light_path: return QStringLiteral("shader.light_path.outputs");
    case K::shader_gradient_ramp: return QStringLiteral("shader.gradient_ramp.outputs");
    case K::shader_image_texture:
    case K::shader_canvas_texture: return QStringLiteral("shader.texture.outputs");
    case K::shader_camera_projection: return QStringLiteral("shader.camera_projection.outputs");
    case K::shader_layer_weight: return QStringLiteral("shader.layer_weight.outputs");
    case K::shader_checker_texture: return QStringLiteral("shader.checker_texture.outputs");
    case K::shader_brick_texture: return QStringLiteral("shader.brick_texture.outputs");
    case K::shader_gradient_texture: return QStringLiteral("shader.gradient_texture.outputs");
    case K::shader_flakes: return QStringLiteral("shader.flakes.outputs");
    case K::shader_wireframe: return QStringLiteral("shader.wireframe.outputs");
    default: return {};
  }
}
}  // namespace

QString node_graph_shader_output_help(const core::PropertyGraphNode& node, std::string_view socket) {
  const auto index = core::graph_shader_named_outputs(node.kind) ? core::graph_shader_output_index(node.kind, socket) : std::nullopt;
  if (!index) return {};
  const auto& output = core::graph_shader_outputs(node.kind)[*index];
  const auto text = [](std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); };
  // Rich text, so Qt wraps the description instead of drawing one long line.
  return "<p>" + text(output.label).toHtmlEscaped() + " · " + text(output.type) + "<br>" +
      attribute_tooltip(shader_outputs_help_id(node.kind)).toHtmlEscaped() + "</p>";
}

QColor graph_socket_color(const QString& type) {
  return QColor(type == "Boolean" ? "#CB9BD8" : type == "Color" ? "#E6B36D" :
      type == "Particles" ? "#E2B7F2" : type == "Prototypes" ? "#D8AB87" :
      type == "Vec2D" || type == "Vector3" ? "#80C6A5" : type == "Enum" ? "#D3C77D" : type == "String" ? "#B2CF87" :
      type == "Integer" ? "#79D0D5" : type == "Number" ? "#95BBD4" : type == "Geometry" ? "#E49E80" : type == "Field" ? "#D3C77D" :
      type == "Effectors" ? "#9FB7E8" : type == "Image" ? "#E596B4" : type == "Mask" ? "#4C86F0" : "#A0ADAD");
}

}  // namespace vecto::ui::windows
