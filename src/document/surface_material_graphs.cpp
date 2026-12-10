#include "vecto/core/surface_material_graphs.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/surface_material.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

using K = PropertyGraphNodeKind;

Color linear(double r, double g, double b) {
    return Color{r, g, b, 1.0, ColorSpace::linear_srgb};
}

// Builds a graph node by node. Nodes are placed in columns left of the Surface Output so the
// graph reads left to right when it is opened.
class GraphBuilder final {
public:
    GraphBuilder() : graph_(new_material_graph()) {}

    PropertyGraphNode& output() {
        return *std::ranges::find(graph_.nodes, K::shader_output, &PropertyGraphNode::kind);
    }

    // A shader node of `type` in column `column` (0 is next to the Surface Output).
    Uuid shader(std::string_view type, int column) {
        PropertyGraphNode node;
        node.id = make_uuid_v7();
        node.position = place(column);
        (void)configure_graph_shader(node, type);
        graph_.nodes.push_back(std::move(node));
        return graph_.nodes.back().id;
    }

    // A value node (Multiply, Lerp, Color Red ...) with its unconnected inputs.
    Uuid value(K kind, int column, std::initializer_list<double> inputs = {}) {
        PropertyGraphNode node;
        node.id = make_uuid_v7();
        node.kind = kind;
        node.position = place(column);
        std::size_t index = 0;
        for (const auto input : inputs) {
            node.input_values[index++] = input;
        }
        graph_.nodes.push_back(std::move(node));
        return graph_.nodes.back().id;
    }

    PropertyGraphNode& node(const Uuid& id) {
        return *std::ranges::find(graph_.nodes, id, &PropertyGraphNode::id);
    }

    // One channel ("r", "g" or "b") of the color `texture` reads, through a Color Red / Green /
    // Blue node: Image and Canvas Textures output Color and Alpha only, as Blender's do.
    Uuid lane(const Uuid& texture, std::string_view channel, int column) {
        const auto kind = channel == "r" ? K::color_red : channel == "g" ? K::color_green : K::color_blue;
        const auto id = value(kind, column);
        wire(texture, id, std::size_t{0});
        return id;
    }

    void set(const Uuid& id, std::string_view property, AnimationValue value) {
        (void)set_graph_shader_value(node(id), property, std::move(value));
    }

    // The output socket wires from `id` read (a node with several results, as Image Texture).
    void read_output(const Uuid& id, std::string socket) {
        sockets_.emplace_back(id, std::move(socket));
    }

    // Wires `from` (the output read_output named) into input `port` of `to`.
    void wire(const Uuid& from, const Uuid& to, std::size_t port) {
        auto& target = node(to);
        if (port >= target.inputs.size()) {
            target.inputs.resize(port + 1);
        }
        target.inputs[port] = from;
        target.input_outputs.resize(target.inputs.size());
        const auto socket = std::ranges::find(sockets_, from, &std::pair<Uuid, std::string>::first);
        target.input_outputs[port] = socket == sockets_.end() ? std::string{} : socket->second;
    }

    // Wires `from` into the socket of shader property `property` of `to`.
    void wire(const Uuid& from, const Uuid& to, std::string_view property) {
        wire(from, to, graph_property_port(node(to), property));
    }

    NodeGraphTag finish(std::string name) {
        graph_.name = std::move(name);
        return std::move(graph_);
    }

private:
    Point place(int column) {
        auto& row = rows_[std::size_t(std::clamp(column, 0, 3))];
        const Point at{360.0 - 260.0 * double(column), 180.0 * double(row) - 200.0};
        ++row;
        return at;
    }

    NodeGraphTag graph_;
    std::vector<std::pair<Uuid, std::string>> sockets_;
    std::array<int, 4> rows_{};
};

// The channel of a packed texture one input reads: "r", "g" or "b" (through a Color Red, Green or
// Blue node), or the texture's own "alpha" output.
std::string lane_output(unsigned channel) {
    switch (channel) {
        case 0: return "r";
        case 1: return "g";
        case 2: return "b";
        default: return "alpha";
    }
}

std::string wrap_choice(int binding, int sampler) {
    // The binding's own wrap (-1: the sampler's), then glTF's GL enums.
    if (binding == 1) {
        return "clamp";
    }
    if (binding == 2) {
        return "mirror";
    }
    if (binding == 0) {
        return "repeat";
    }
    return sampler == 33071 ? "clamp" : sampler == 33648 ? "mirror" : "repeat";
}

// The texture uses of one imported material.
class ImportedGraph final {
public:
    ImportedGraph(const GltfSource& source, const Uuid& reference) : source_(source), reference_(reference) {}

    // An Image Texture node reading `binding`'s embedded texture: `output` is "color", "alpha" or
    // a channel ("r", "g", "b"), which returns the Color Red / Green / Blue node reading it.
    std::optional<Uuid> texture(const GltfTextureBinding& binding, bool color, std::string output, int column) {
        if (!binding.texture || *binding.texture >= source_.textures.size()) {
            return std::nullopt;
        }
        const bool channel = output == "r" || output == "g" || output == "b";
        const auto id = builder.shader("shader_image_texture", column);
        builder.set(id, kShaderInterpretation, std::string(color ? "color" : "data"));
        builder.read_output(id, channel ? std::string("color") : output);
        builder.set(id, "shader.uv_set", std::string(binding.uv == 1 ? "uv1" : "uv0"));
        const auto& sampler = source_.textures[*binding.texture];
        builder.set(id, kShaderWrapU, wrap_choice(binding.wrap_u, sampler.wrap_s));
        builder.set(id, kShaderWrapV, wrap_choice(binding.wrap_v, sampler.wrap_t));
        // KHR_texture_transform: the node's mapping is the same affine map (scale, then
        // rotation, then offset), with the rotation in degrees.
        builder.set(id, "shader.offset_u", binding.offset[0]);
        builder.set(id, "shader.offset_v", binding.offset[1]);
        builder.set(id, "shader.scale_u", std::clamp(binding.scale[0], 0.001, 100000.0));
        builder.set(id, "shader.scale_v", std::clamp(binding.scale[1], 0.001, 100000.0));
        builder.set(id, "shader.rotation", std::fmod(binding.rotation * 180.0 / std::numbers::pi, 360.0));
        auto& node = builder.node(id);
        node.texture_source.kind = GraphTextureSourceKind::imported;
        node.texture_source.target = reference_;
        node.texture_source.texture = std::uint32_t(*binding.texture);
        return channel ? builder.lane(id, output, column) : id;
    }

    // `factor` times the number read from `texture`, or the texture alone for factor 1.
    Uuid scaled(const Uuid& texture, double factor) {
        if (factor == 1.0) {
            return texture;
        }
        const auto multiply = builder.value(K::multiply, 1, {0.0, factor});
        builder.wire(texture, multiply, 0);
        return multiply;
    }

    // `factor` times the color read from `texture`, or the texture alone for white.
    Uuid tinted(const Uuid& texture, const std::array<float, 3>& factor) {
        if (factor == std::array<float, 3>{1, 1, 1}) {
            return texture;
        }
        const auto mix = builder.shader("shader_mix", 1);
        builder.set(mix, "shader.mix_mode", std::string("multiply"));
        builder.set(mix, "shader.factor", 1.0);
        builder.set(mix, "shader.color_b", linear(factor[0], factor[1], factor[2]));
        builder.wire(texture, mix, "shader.color_a");
        return mix;
    }

    GraphBuilder builder;

private:
    const GltfSource& source_;
    Uuid reference_;
};

}  // namespace

NodeGraphTag imported_material_graph(const GltfSource& source, std::size_t index, const Uuid& reference) {
    const auto& material = source.materials.at(index);
    ImportedGraph graph(source, reference);
    auto& builder = graph.builder;
    const auto output = builder.output().id;

    // Settings and constant factors (4.5).
    builder.set(output, kShaderAlphaMode,
                std::string(material.alpha == GltfAlpha::mask    ? "mask"
                            : material.alpha == GltfAlpha::blend ? "blend"
                                                                 : "opaque"));
    builder.set(output, kShaderAlphaCutoff, std::clamp(double(material.alpha_cutoff), 0.0, 1.0));
    builder.set(output, kShaderDoubleSided, material.double_sided);
    builder.set(output, kShaderUnlit, material.unlit);
    const auto& base = material.base_color;
    builder.set(output, kShaderBaseColor, linear(base[0], base[1], base[2]));
    // Opacity is OpenPBR geometry_opacity, which the path tracer always applies (4.5), so the
    // file's alpha mode is expressed in the graph: OPAQUE ignores alpha (Opacity 1), MASK cuts
    // at the cutoff (1 at or above it, else 0), BLEND passes alpha through.
    const auto cutoff = std::clamp(double(material.alpha_cutoff), 0.0, 1.0);
    const auto factor = std::clamp(double(base[3]), 0.0, 1.0);
    builder.set(output, kShaderOpacity,
                material.alpha == GltfAlpha::opaque ? 1.0
                : material.alpha == GltfAlpha::mask ? (factor >= cutoff ? 1.0 : 0.0)
                                                    : factor);
    builder.set(output, kShaderMetallic, std::clamp(double(material.metallic), 0.0, 1.0));
    builder.set(output, kShaderRoughness, std::clamp(double(material.roughness), 0.0, 1.0));
    builder.set(output, kShaderCoat, std::clamp(double(material.coat), 0.0, 1.0));
    builder.set(output, kShaderTransmission, std::clamp(double(material.transmission), 0.0, 1.0));
    builder.set(output, kShaderIor, std::clamp(double(material.ior), 1.0, 3.0));
    builder.set(output, kShaderSubsurface, std::clamp(double(material.subsurface_weight), 0.0, 1.0));
    builder.set(output, kShaderSubsurfaceRadius, std::clamp(double(material.subsurface_radius), 0.0, 100000.0));
    // Emission is a 0-1 color times a strength: an emissive factor above 1 moves into the
    // strength.
    const auto& emissive = material.emissive;
    const double strength = std::max({1.0, double(emissive[0]), double(emissive[1]), double(emissive[2])});
    std::array<float, 3> emission{float(emissive[0] / strength), float(emissive[1] / strength),
                                  float(emissive[2] / strength)};
    builder.set(output, kShaderEmission, linear(emission[0], emission[1], emission[2]));
    builder.set(output, kShaderEmissionStrength, std::min(strength, 10000.0));

    // Base Color and its alpha (an OPAQUE file's alpha is ignored).
    if (const auto color = graph.texture(material.base_map, true, "color", 2)) {
        builder.wire(graph.tinted(*color, {base[0], base[1], base[2]}), output, kShaderBaseColor);
        if (material.alpha != GltfAlpha::opaque) {
            const auto alpha = graph.scaled(*graph.texture(material.base_map, true, "alpha", 2), base[3]);
            if (material.alpha == GltfAlpha::mask) {
                // 1 - (alpha < cutoff): glTF keeps a texel whose alpha reaches the cutoff.
                const auto below = builder.value(K::less, 1, {0.0, cutoff});
                builder.wire(alpha, below, 0);
                const auto kept = builder.value(K::subtract, 0, {1.0, 0.0});
                builder.wire(below, kept, 1);
                builder.wire(kept, output, kShaderOpacity);
            } else {
                builder.wire(alpha, output, kShaderOpacity);
            }
        }
    }
    // Metallic and Roughness: lanes of the packed texture (glTF: blue and green).
    const auto& packed = material.metal_rough_map;
    if (const auto metallic = graph.texture(packed, false, lane_output(packed.channel), 2)) {
        builder.wire(graph.scaled(*metallic, material.metallic), output, kShaderMetallic);
        const auto roughness = graph.texture(packed, false, lane_output(packed.secondary_channel), 2);
        builder.wire(graph.scaled(*roughness, material.roughness), output, kShaderRoughness);
    }
    // Occlusion: the texture is the Occlusion Map, the file's strength the Occlusion setting
    // (used AO = 1 + strength * (texture - 1), SG-007).
    const auto& occlusion = material.occlusion_map;
    if (const auto ao = graph.texture(occlusion, false, lane_output(occlusion.channel), 2)) {
        builder.set(output, kShaderOcclusionStrength, std::clamp(occlusion.strength, 0.0, 1.0));
        builder.wire(*ao, output, kShaderOcclusion);
    }
    // Normal: the tangent-space texture through a Normal Map scaled by the file's scale.
    if (const auto normal = graph.texture(material.normal_map, false, "color", 2)) {
        const auto map = builder.shader("shader_normal_map", 1);
        builder.set(map, "shader.strength", std::clamp(material.normal_map.strength, 0.0, 10.0));
        builder.wire(*normal, map, "shader.normal_color");
        builder.wire(map, output, std::size_t{0});
    }
    // Emission: factor times texture.
    if (const auto color = graph.texture(material.emissive_map, true, "color", 2)) {
        builder.wire(graph.tinted(*color, emission), output, kShaderEmission);
    }
    return builder.finish(material.name.empty() ? std::string("Material") : material.name);
}

std::optional<NodeGraphTag> material_object_graph(const Document& document, const Uuid& material_object) {
    if (!is_material(document, material_object)) {
        return std::nullopt;
    }
    const auto outputs = object_image_outputs(document, material_object);
    const auto find = [&](std::string_view name) -> const GraphImageOutput* {
        const auto found = std::ranges::find(outputs, name, &GraphImageOutput::name);
        return found == outputs.end() ? nullptr : &*found;
    };
    GraphBuilder builder;
    const auto output = builder.output().id;
    // Missing channels take the neutral defaults of procedural-materials.md 8: 50 % grey,
    // rough 0.5, not metallic, flat normal, no occlusion, no emission, opaque.
    builder.set(output, kShaderBaseColor, linear(0.5, 0.5, 0.5));
    builder.set(output, kShaderRoughness, 0.5);
    builder.set(output, kShaderMetallic, 0.0);
    const auto channel = [&](std::string_view name, bool color, std::string_view texture_output, int column) {
        const bool lane = texture_output == "r" || texture_output == "g" || texture_output == "b";
        const auto id = builder.shader("shader_canvas_texture", column);
        builder.set(id, kShaderInterpretation, std::string(color ? "color" : "data"));
        builder.read_output(id, std::string(lane ? "color" : texture_output));
        auto& node = builder.node(id);
        node.texture_source.kind = GraphTextureSourceKind::material_channel;
        node.texture_source.target = material_object;
        node.texture_source.channel = std::string(name);
        return lane ? builder.lane(id, texture_output, column) : id;
    };
    if (find(kMaterialBaseColorChannel)) {
        builder.wire(channel(kMaterialBaseColorChannel, true, "color", 1), output, kShaderBaseColor);
    }
    if (const auto* normal = find(kMaterialNormalChannel)) {
        const auto map = builder.shader("shader_normal_map", 1);
        const auto* object = document.object_of(material_object);
        const PropertyGraphNode* node = nullptr;
        for (const auto& tag : object ? object->node_graphs : std::vector<NodeGraphTag>{}) {
            if (tag.id == normal->tag) {
                const auto* graph = graph_instance_source(document, tag);
                node = graph ? graph_node(*graph, normal->node) : nullptr;
            }
        }
        if (node && image_output_normal_convention(*node) == NormalMapConvention::directx) {
            builder.set(map, "shader.convention", std::string("directx"));
        }
        builder.wire(channel(kMaterialNormalChannel, false, "color", 2), map, "shader.normal_color");
        builder.wire(map, output, std::size_t{0});
    }
    if (find(kMaterialRoughnessChannel)) {
        builder.wire(channel(kMaterialRoughnessChannel, false, "r", 1), output, kShaderRoughness);
    }
    if (find(kMaterialMetallicChannel)) {
        builder.wire(channel(kMaterialMetallicChannel, false, "r", 1), output, kShaderMetallic);
    }
    if (find(kMaterialAoChannel)) {
        builder.wire(channel(kMaterialAoChannel, false, "r", 1), output, kShaderOcclusion);
    }
    if (find(kMaterialEmissiveChannel)) {
        builder.set(output, kShaderEmission, linear(1, 1, 1));
        builder.wire(channel(kMaterialEmissiveChannel, true, "color", 1), output, kShaderEmission);
    }
    if (find("Opacity")) {
        builder.set(output, kShaderAlphaMode, std::string("blend"));
        builder.wire(channel("Opacity", false, "r", 1), output, kShaderOpacity);
    }
    // Height drives Displacement (SG-007). The Material object's Displacement Scale and Midlevel
    // (sampled values when `document` is the displayed document) size it on the Surface Output.
    if (const auto* primitive = document.find_primitive(material_object)) {
        builder.set(output, kShaderDisplacementScale, primitive->material_displacement_scale);
        builder.set(output, kShaderDisplacementMidlevel, primitive->material_displacement_midlevel);
    }
    if (find(kMaterialHeightChannel)) {
        builder.wire(channel(kMaterialHeightChannel, false, "r", 2), output, kShaderDisplacement);
    }
    const auto* object = document.object_of(material_object);
    return builder.finish(object && !object->name.empty() ? object->name : std::string("Material"));
}

}  // namespace vecto::core
