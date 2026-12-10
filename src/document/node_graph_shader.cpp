#include "vecto/core/graph_shader.hpp"

#include "vecto/core/surface_material.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

using K = PropertyGraphNodeKind;

Color linear(double r, double g, double b) {
    return Color{r, g, b, 1.0, ColorSpace::linear_srgb};
}

NativeGraphProperty number(std::string_view id, std::string_view label, double initial, double low, double high,
                           double step = 0.01) {
    return NativeGraphProperty{std::string(id), std::string(label), initial, {}, low, high, step};
}

NativeGraphProperty integer(std::string_view id, std::string_view label, std::int64_t initial, std::int64_t low,
                            std::int64_t high) {
    return NativeGraphProperty{std::string(id), std::string(label), initial, {}, double(low), double(high), 1};
}

NativeGraphProperty color(std::string_view id, std::string_view label, Color initial) {
    return NativeGraphProperty{std::string(id), std::string(label), initial};
}

NativeGraphProperty choice(std::string_view id, std::string_view label, std::string_view initial,
                           std::string_view choices, std::string_view labels) {
    NativeGraphProperty result{std::string(id), std::string(label), std::string(initial), std::string(choices)};
    result.choice_labels = std::string(labels);
    return result;
}

NativeGraphProperty boolean(std::string_view id, std::string_view label, bool initial) {
    return NativeGraphProperty{std::string(id), std::string(label), initial};
}

NativeGraphNodeType make_type(K kind, std::vector<NativeGraphProperty> properties) {
    const auto* info = graph_node_type(kind);
    return NativeGraphNodeType{std::string(info->id), std::string(info->label), std::move(properties)};
}

const std::vector<NativeGraphNodeType>& types() {
    static const auto result = [] {
        const auto surface = new_surface_material();
        std::vector<NativeGraphNodeType> all;
        all.push_back(make_type(K::shader_output, {
            color(kShaderBaseColor, "Base Color",
                  linear(surface.base_color[0], surface.base_color[1], surface.base_color[2])),
            number(kShaderMetallic, "Metallic", surface.metallic, 0, 1),
            number(kShaderRoughness, "Roughness", surface.roughness, 0, 1),
            number(kShaderCoat, "Coat", 0, 0, 1),
            number(kShaderTransmission, "Transmission", 0, 0, 1),
            number(kShaderSubsurface, "Subsurface", 0, 0, 1),
            number(kShaderIor, "IOR", 1.5, 1, 3),
            number(kShaderSubsurfaceRadius, "Subsurface Radius", 10, 0, 100000, 1),
            color(kShaderEmission, "Emission", linear(0, 0, 0)),
            number(kShaderEmissionStrength, "Emission Strength", 1, 0, 10000, 0.1),
            number(kShaderOpacity, "Opacity", 1, 0, 1),
            number(kShaderOcclusion, "Occlusion Map", 1, 0, 1),
            number(kShaderOcclusionStrength, "Occlusion", surface.occlusion_strength, 0, 1),
            number(kShaderDisplacement, "Displacement", 0.5, 0, 1),
            number(kShaderDisplacementScale, "Displacement Scale", surface.displacement_scale, 0, 10000, 0.1),
            number(kShaderDisplacementMidlevel, "Midlevel", surface.displacement_midlevel, 0, 1),
            choice(kShaderAlphaMode, "Alpha Mode", "opaque", "opaque|mask|blend", "Opaque|Mask|Blend"),
            number(kShaderAlphaCutoff, "Alpha Cutoff", 0.5, 0, 1),
            boolean(kShaderDoubleSided, "Double Sided", true),
            boolean(kShaderUnlit, "Unlit", false),
            // OpenPBR layer settings (graph_shader.hpp), appended so saved wires keep their ports.
            number(kShaderDiffuseRoughness, "Diffuse Roughness", surface.diffuse_roughness, 0, 1),
            number(kShaderSpecular, "Specular", surface.specular, 0, 1),
            color(kShaderSpecularColor, "Specular Color", linear(1, 1, 1)),
            color(kShaderCoatColor, "Coat Color", linear(1, 1, 1)),
            number(kShaderCoatRoughness, "Coat Roughness", surface.coat_roughness, 0, 1),
            number(kShaderCoatIor, "Coat IOR", surface.coat_ior, 1, 3),
            number(kShaderCoatDarkening, "Coat Darkening", surface.coat_darkening, 0, 1),
            color(kShaderTransmissionColor, "Transmission Color", linear(1, 1, 1)),
            number(kShaderTransmissionDepth, "Transmission Depth", surface.transmission_depth, 0, 100000, 1),
            number(kShaderThinFilm, "Thin Film", surface.thin_film, 0, 1),
            number(kShaderThinFilmThickness, "Thin Film Thickness", surface.thin_film_thickness, 0, 2000, 1),
            number(kShaderThinFilmIor, "Thin Film IOR", surface.thin_film_ior, 1, 3),
            boolean(kShaderShadowCatcher, "Shadow Catcher", false),
            boolean(kShaderShadowsOnTransparent, "Shadows on Transparent", true),
        }));
        all.push_back(make_type(K::shader_position, {
            choice("shader.space", "Space", "world", "world|object", "World|Object"),
        }));
        all.push_back(make_type(K::shader_normal, {}));
        all.push_back(make_type(K::shader_uv, {
            choice("shader.uv_set", "UV Set", "uv0", "uv0|uv1", "UV 0|UV 1"),
        }));
        // View Direction, Object Info, Texture Coordinate, Particle Info and Light Path have
        // one output socket per result (graph_shader_outputs) and no settings beyond UV Set.
        all.push_back(make_type(K::shader_view_direction, {}));
        all.push_back(make_type(K::shader_object_info, {}));
        // Texture Coordinate (5.3): Blender's node. UV Set applies to the UV output.
        all.push_back(make_type(K::shader_texture_coordinate, {
            choice("shader.uv_set", "UV Set", "uv0", "uv0|uv1", "UV 0|UV 1"),
        }));
        // Particle Info (5.3, SG-005).
        all.push_back(make_type(K::shader_particle_info, {}));
        // Clone Info (5.3): what the Cloner and its Effectors gave the shaded clone.
        all.push_back(make_type(K::shader_clone_info, {}));
        // Light Path (5.3): the ray that reached the point.
        all.push_back(make_type(K::shader_light_path, {}));
        // Ray Switch (5.3): one value per kind of ray, Shadow > Camera > Transmission > Reflection >
        // Diffuse > Default.
        all.push_back(make_type(K::shader_ray_switch, {
            color("shader.ray_camera", "Camera", linear(1, 1, 1)),
            color("shader.ray_shadow", "Shadow", linear(1, 1, 1)),
            color("shader.ray_reflection", "Reflection", linear(1, 1, 1)),
            color("shader.ray_diffuse", "Diffuse", linear(1, 1, 1)),
            color("shader.ray_transmission", "Transmission", linear(1, 1, 1)),
            color("shader.ray_default", "Default", linear(1, 1, 1)),
        }));
        all.push_back(make_type(K::shader_mix, {
            choice("shader.mix_mode", "Mode", "mix",
                   "mix|add|multiply|screen|overlay|darken|lighten|difference|subtract",
                   "Mix|Add|Multiply|Screen|Overlay|Darken|Lighten|Difference|Subtract"),
            number("shader.factor", "Factor", 0.5, 0, 1),
            color("shader.color_a", "A", linear(0.5, 0.5, 0.5)),
            color("shader.color_b", "B", linear(1, 1, 1)),
        }));
        all.push_back(make_type(K::shader_gradient_ramp, {
            number("shader.factor", "Factor", 0.5, 0, 1),
        }));
        all.push_back(make_type(K::shader_levels, {
            color("shader.color", "Color", linear(1, 1, 1)),
            number("shader.input_black", "Input Black", 0, 0, 1),
            number("shader.input_white", "Input White", 1, 0, 1),
            number("shader.gamma", "Gamma", 1, 0.01, 10),
            number("shader.output_black", "Output Black", 0, 0, 1),
            number("shader.output_white", "Output White", 1, 0, 1),
        }));
        all.push_back(make_type(K::shader_hue_saturation, {
            color("shader.color", "Color", linear(1, 1, 1)),
            number("shader.hue", "Hue", 0, -180, 180, 1),
            number("shader.saturation", "Saturation", 1, 0, 2),
            number("shader.value", "Value", 1, 0, 2),
            number("shader.factor", "Factor", 1, 0, 1),
        }));
        all.push_back(make_type(K::shader_noise, {
            number("shader.size", "Size", 100, 0.001, 1000000, 1),
            number("shader.detail", "Detail", 3, 1, 8, 1),
            number("shader.noise_roughness", "Roughness", 0.5, 0, 1),
            number("shader.lacunarity", "Lacunarity", 2, 1, 8),
            number("shader.evolution", "Evolution", 0, -1000000, 1000000),
            number("shader.seed", "Seed", 0, 0, 1000000, 1),
        }));
        all.push_back(make_type(K::shader_color, {
            color("shader.value_color", "Color", linear(1, 1, 1)),
        }));
        // Image and Canvas Texture share their settings (5.5); only the source differs.
        const auto texture_settings = [] {
            return std::vector<NativeGraphProperty>{
                choice(kShaderProjection, "Projection", "uv", "uv|planar|triplanar", "UV|Planar|Triplanar"),
                choice("shader.uv_set", "UV Set", "uv0", "uv0|uv1", "UV 0|UV 1"),
                choice(kShaderInterpretation, "Interpretation", "color", "color|data", "Color|Data"),
                choice(kShaderWrapU, "Wrap U", "repeat", "repeat|clamp|mirror", "Repeat|Clamp|Mirror"),
                choice(kShaderWrapV, "Wrap V", "repeat", "repeat|clamp|mirror", "Repeat|Clamp|Mirror"),
                number("shader.offset_u", "Offset U", 0, -100000, 100000),
                number("shader.offset_v", "Offset V", 0, -100000, 100000),
                number("shader.scale_u", "Scale U", 1, 0.001, 100000),
                number("shader.scale_v", "Scale V", 1, 0.001, 100000),
                number("shader.rotation", "Rotation", 0, -360, 360, 1),
                number("shader.blend", "Blend", 0.2, 0, 1),
            };
        };
        // An Image Texture also plays a numbered file series (texture_sequence.hpp). Frame Start
        // and Frame End start at the assigned file's number, so a still shows that file.
        auto image_settings = texture_settings();
        image_settings.push_back(choice(kShaderTiming, "Timing", "frame", "frame|time|range", "Frame|Time|Range"));
        image_settings.push_back(integer(kShaderRangeStart, "Range Start", 0, -1000000, 1000000));
        image_settings.push_back(integer(kShaderRangeEnd, "Range End", 100, -1000000, 1000000));
        image_settings.push_back(integer(kShaderLoops, "Loops", 0, 0, 100000));
        image_settings.push_back(integer(kShaderFrameStart, "Frame Start", 0, 0, 999999999));
        image_settings.push_back(integer(kShaderFrameEnd, "Frame End", 0, 0, 999999999));
        image_settings.push_back(integer(kShaderFrameRate, "Frame Rate", 24, 1, 1000));
        image_settings.push_back(integer(kShaderStartOffset, "Start Offset", 0, -999999999, 999999999));
        all.push_back(make_type(K::shader_image_texture, std::move(image_settings)));
        all.push_back(make_type(K::shader_canvas_texture, texture_settings()));
        // Mapping (5.5): Blender's Mapping node. Its Vector socket leads; Location, Rotation
        // (Euler X, Y, Z in degrees) and Scale are settings, each wireable per component.
        all.push_back(make_type(K::shader_mapping, {
            choice("shader.mapping_type", "Type", "point", "point|texture|vector|normal", "Point|Texture|Vector|Normal"),
            number("shader.mapping_location_x", "Location X", 0, -100000, 100000),
            number("shader.mapping_location_y", "Location Y", 0, -100000, 100000),
            number("shader.mapping_location_z", "Location Z", 0, -100000, 100000),
            number("shader.mapping_rotation_x", "Rotation X", 0, -100000, 100000, 1),
            number("shader.mapping_rotation_y", "Rotation Y", 0, -100000, 100000, 1),
            number("shader.mapping_rotation_z", "Rotation Z", 0, -100000, 100000, 1),
            number("shader.mapping_scale_x", "Scale X", 1, -100000, 100000),
            number("shader.mapping_scale_y", "Scale Y", 1, -100000, 100000),
            number("shader.mapping_scale_z", "Scale Z", 1, -100000, 100000),
        }));
        // Camera Projection (5.5): a camera's frame as a coordinate. Its camera is the node's
        // reference (empty: the shaded object's artboard output camera).
        all.push_back(make_type(K::shader_camera_projection, {}));
        all.push_back(make_type(K::shader_normal_map, {
            color("shader.normal_color", "Color", linear(0.5, 0.5, 1)),
            number("shader.strength", "Strength", 1, 0, 10),
            choice("shader.convention", "Convention", "opengl", "opengl|directx", "OpenGL|DirectX"),
        }));
        // Bump (5.4, SG-007): its Normal socket leads (graph_native_input_count).
        all.push_back(make_type(K::shader_bump, {
            number(kShaderBumpHeight, "Height", 0.5, 0, 1),
            number(kShaderBumpStrength, "Strength", 1, 0, 1),
            number(kShaderBumpDistance, "Distance", 10, 0, 10000, 0.1),
            boolean(kShaderBumpInvert, "Invert", false),
        }));
        // Flakes (5.4): Vector and Normal lead (graph_native_input_count). Size 0.1 document
        // units is 1 mm at the path tracer's 0.01 m per unit: a coarse metallic, larger than
        // real 20-50 micrometre flakes so single sparkles read.
        all.push_back(make_type(K::shader_flakes, {
            number(kShaderFlakesSize, "Size", 0.1, 0.001, 100000),
            number(kShaderFlakesCoverage, "Coverage", 0.6, 0, 1),
            number(kShaderFlakesSpread, "Orientation Randomness", 20, 0, 90, 1),
            number(kShaderFlakesLayers, "Layers", 2, 1, 3, 1),
            number(kShaderFlakesSeed, "Seed", 0, 0, 1000000, 1),
            number(kShaderFlakesColorVariation, "Color Variation", 0.1, 0, 1),
            color(kShaderFlakesColor, "Flake Color", linear(0.9, 0.9, 0.9)),
        }));
        // Bevel (5.4): its Normal socket leads, as Bump's. Radius 5 document units is Blender's
        // 0.05 m at the path tracer's 0.01 m per unit (kWorldUnitsPerPixel); Samples as Cycles.
        all.push_back(make_type(K::shader_bevel, {
            number(kShaderBevelRadius, "Radius", 5, 0, 1000, 0.1),
            integer(kShaderBevelSamples, "Samples", 4, 2, 16),
        }));
        // Fresnel and Layer Weight (5.4): Blender's nodes; the Normal socket leads.
        all.push_back(make_type(K::shader_fresnel, {
            number("shader.fresnel_ior", "IOR", 1.45, 0, 1000),
        }));
        all.push_back(make_type(K::shader_layer_weight, {
            number("shader.layer_blend", "Blend", 0.5, 0, 1),
        }));
        // Checker, Brick and Gradient Texture (5.5): Blender's defaults and ranges; the Vector
        // socket leads (unconnected, Generated).
        all.push_back(make_type(K::shader_checker_texture, {
            color("shader.checker_color1", "Color1", linear(0.8, 0.8, 0.8)),
            color("shader.checker_color2", "Color2", linear(0.2, 0.2, 0.2)),
            number("shader.checker_scale", "Scale", 5, -1000, 1000, 0.1),
        }));
        all.push_back(make_type(K::shader_brick_texture, {
            color("shader.brick_color1", "Color1", linear(0.8, 0.8, 0.8)),
            color("shader.brick_color2", "Color2", linear(0.2, 0.2, 0.2)),
            color("shader.brick_mortar", "Mortar", linear(0, 0, 0)),
            number("shader.brick_scale", "Scale", 5, -1000, 1000, 0.1),
            number("shader.brick_mortar_size", "Mortar Size", 0.02, 0, 0.125, 0.001),
            number("shader.brick_mortar_smooth", "Mortar Smooth", 0.1, 0, 1),
            number("shader.brick_bias", "Bias", 0, -1, 1),
            number("shader.brick_width", "Brick Width", 0.5, 0.01, 100),
            number("shader.brick_row_height", "Row Height", 0.25, 0.01, 100),
            number("shader.brick_offset", "Offset", 0.5, 0, 1),
            number("shader.brick_offset_frequency", "Offset Frequency", 2, 1, 99, 1),
            number("shader.brick_squash", "Squash", 1, 0, 99),
            number("shader.brick_squash_frequency", "Squash Frequency", 2, 1, 99, 1),
        }));
        all.push_back(make_type(K::shader_gradient_texture, {
            choice("shader.gradient_type", "Type", "linear",
                   "linear|quadratic|easing|diagonal|spherical|quadratic_sphere|radial",
                   "Linear|Quadratic|Easing|Diagonal|Spherical|Quadratic Sphere|Radial"),
        }));
        // Wireframe (5.3): Redshift's Wireframe with Blender's Pixel Size as Units.
        all.push_back(make_type(K::shader_wireframe, {
            color(kShaderWireframeColor, "Wire Color", linear(1, 1, 1)),
            color(kShaderWireframeBackground, "Background", linear(0, 0, 0)),
            number(kShaderWireframeThickness, "Thickness", 1, 0, 1000, 0.1),
            choice(kShaderWireframeUnits, "Units", "pixels", "pixels|document", "Pixels|Document Units"),
            boolean(kShaderWireframeHideInternal, "Hide Internal Edges", true),
        }));
        return all;
    }();
    return result;
}

bool valid_value(const NativeGraphProperty& spec, const AnimationValue& value) {
    if (spec.initial.index() != value.index() || !finite_animation_value(value)) {
        return false;
    }
    if (const auto* n = std::get_if<double>(&value)) {
        return *n >= spec.minimum && *n <= spec.maximum;
    }
    if (const auto* n = std::get_if<std::int64_t>(&value)) {
        return double(*n) >= spec.minimum && double(*n) <= spec.maximum;
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return !text->empty() && text->find('|') == std::string::npos &&
               ("|" + spec.choices + "|").find("|" + *text + "|") != std::string::npos;
    }
    if (const auto* c = std::get_if<Color>(&value)) {
        return valid_color(*c);
    }
    return true;
}

std::string_view value_type(const AnimationValue& value) {
    if (std::holds_alternative<Color>(value)) {
        return "Color";
    }
    if (std::holds_alternative<std::string>(value)) {
        return "Enum";
    }
    if (std::holds_alternative<bool>(value)) {
        return "Boolean";
    }
    return "Number";
}

std::string_view leading_socket(K kind) {
    if (kind == K::shader_noise) {
        return kShaderPositionSocket;
    }
    if (kind == K::shader_mapping) {
        return kShaderVectorSocket;
    }
    if (graph_shader_procedural_texture(kind)) {
        return kShaderProceduralVectorSocket;
    }
    return graph_shader_texture(kind) ? kShaderMappingSocket : kShaderNormalSocket;
}

// Image Texture reads Images, Canvas Texture live artwork; other kinds have no source. Only the
// form is checked: a source deleted since keeps its value and reads as missing (5.5).
bool valid_texture_source(const PropertyGraphNode& node) {
    using S = GraphTextureSourceKind;
    const auto& source = node.texture_source;
    if (source.kind == S::none) {
        return source == GraphTextureSource{};
    }
    if (source.target.empty() || !std::isfinite(source.bounds.x) || !std::isfinite(source.bounds.y) ||
        !std::isfinite(source.bounds.width) || !std::isfinite(source.bounds.height)) {
        return false;
    }
    if (source.kind == S::material_channel ? source.channel.empty() : !source.channel.empty()) {
        return false;
    }
    if (source.kind != S::group && source.bounds != Rect{}) {
        return false;
    }
    if (source.kind != S::imported && source.texture != 0) {
        return false;
    }
    // Image Texture reads a document Image or a texture embedded in an imported glTF file.
    if (node.kind == K::shader_image_texture) {
        return source.kind == S::image || source.kind == S::imported;
    }
    return node.kind == K::shader_canvas_texture &&
           (source.kind == S::artboard || source.kind == S::group || source.kind == S::material_channel);
}

}  // namespace

const NativeGraphNodeType* graph_shader_type(K kind) {
    if (!graph_is_shader(kind)) {
        return nullptr;
    }
    const auto& all = types();
    const auto at = std::ranges::find(all, graph_node_type(kind)->id, &NativeGraphNodeType::id);
    return at == all.end() ? nullptr : &*at;
}

bool configure_graph_shader(PropertyGraphNode& node, std::string_view id) {
    const auto at = std::ranges::find(kGraphNodeTypes, id, &GraphNodeType::id);
    const auto* type = at != kGraphNodeTypes.end() ? graph_shader_type(at->kind) : nullptr;
    if (!type) {
        return false;
    }
    node.kind = at->kind;
    node.native_type = id;
    node.native_values.clear();
    node.input_properties.clear();
    node.input_outputs.clear();
    if (node.kind == K::shader_output || node.kind == K::shader_bump || node.kind == K::shader_bevel) {
        node.input_properties.push_back(std::string(kShaderNormalSocket));
    }
    if (node.kind == K::shader_output) {
        node.input_properties.push_back(std::string(kShaderCoatNormalSocket));
    }
    if (node.kind == K::shader_noise) {
        node.input_properties.push_back(std::string(kShaderPositionSocket));
    }
    if (graph_shader_texture(node.kind)) {
        node.input_properties.push_back(std::string(kShaderMappingSocket));
    }
    if (node.kind == K::shader_mapping) {
        node.input_properties.push_back(std::string(kShaderVectorSocket));
    }
    if (node.kind == K::shader_fresnel || node.kind == K::shader_layer_weight) {
        node.input_properties.push_back(std::string(kShaderNormalSocket));
    }
    if (graph_shader_procedural_texture(node.kind)) {
        node.input_properties.push_back(std::string(kShaderProceduralVectorSocket));
    }
    if (node.kind == K::shader_flakes) {
        node.input_properties.push_back(std::string(kShaderFlakesVectorSocket));
        node.input_properties.push_back(std::string(kShaderNormalSocket));
    }
    for (const auto& spec : type->properties) {
        node.input_properties.push_back(spec.id);
        node.native_values.push_back(spec.initial);
    }
    node.inputs.assign(std::max(std::size_t{5}, node.input_properties.size()), {});
    node.gradient_stops = node.kind == K::shader_gradient_ramp ? default_shader_ramp() : std::vector<GradientStop>{};
    node.texture_source = {};
    return true;
}

bool valid_graph_shader(const PropertyGraphNode& node) {
    const auto* type = graph_shader_type(node.kind);
    const auto count = graph_native_input_count(node.kind);
    if (!type || node.native_type != type->id || node.native_values.size() != type->properties.size() ||
        node.input_properties.size() != count + type->properties.size()) {
        return false;
    }
    if (count == 1 && node.input_properties[0] != leading_socket(node.kind)) {
        return false;
    }
    if (node.kind == K::shader_flakes &&
        (node.input_properties[0] != kShaderFlakesVectorSocket || node.input_properties[1] != kShaderNormalSocket)) {
        return false;
    }
    if (node.kind == K::shader_output &&
        (node.input_properties[0] != kShaderNormalSocket || node.input_properties[1] != kShaderCoatNormalSocket)) {
        return false;
    }
    for (std::size_t i = 0; i < type->properties.size(); ++i) {
        if (node.input_properties[count + i] != type->properties[i].id ||
            !valid_value(type->properties[i], node.native_values[i])) {
            return false;
        }
    }
    if (!valid_texture_source(node)) {
        return false;
    }
    return node.kind == K::shader_gradient_ramp ? valid_shader_ramp(node.gradient_stops) : node.gradient_stops.empty();
}

void upgrade_graph_shader_layout(PropertyGraphNode& node) {
    const auto* type = graph_shader_type(node.kind);
    if (!type) {
        return;
    }
    auto& ports = node.input_properties;
    if (node.kind == K::shader_output && !ports.empty() && ports[0] == kShaderNormalSocket &&
        (ports.size() < 2 || ports[1] != kShaderCoatNormalSocket)) {
        ports.insert(ports.begin() + 1, std::string(kShaderCoatNormalSocket));
        node.inputs.insert(node.inputs.begin() + std::ptrdiff_t(std::min<std::size_t>(1, node.inputs.size())), std::nullopt);
        if (node.input_outputs.size() > 1) {
            node.input_outputs.insert(node.input_outputs.begin() + 1, std::string{});
        }
    }
    // Settings appended to a type (the Surface Output's OpenPBR layers) keep the earlier look
    // at their defaults.
    const auto count = graph_native_input_count(node.kind);
    if (node.native_values.size() >= type->properties.size() || ports.size() != count + node.native_values.size()) {
        return;
    }
    for (std::size_t i = node.native_values.size(); i < type->properties.size(); ++i) {
        node.native_values.push_back(type->properties[i].initial);
        ports.push_back(type->properties[i].id);
    }
    if (node.inputs.size() < ports.size()) {
        node.inputs.resize(ports.size());
    }
}

bool valid_graph_shader_value(const PropertyGraphNode& node, std::string_view field, const AnimationValue& value) {
    const auto* type = graph_shader_type(node.kind);
    if (!type) {
        return false;
    }
    const auto at = std::ranges::find(type->properties, field, &NativeGraphProperty::id);
    return at != type->properties.end() && valid_value(*at, value);
}

std::string_view graph_shader_input_type(const PropertyGraphNode& node, std::size_t port) {
    const auto* type = graph_shader_type(node.kind);
    const auto count = graph_native_input_count(node.kind);
    if (!type) {
        return {};
    }
    if (port < count) {
        // A texture node's Vector is a Vector3 like Blender's: UV reads its X and Y, Planar and
        // Triplanar a position (5.5). Mapping's Vector too.
        return "Vector3";
    }
    const auto index = port - count;
    return index < type->properties.size() ? value_type(type->properties[index].initial) : std::string_view{};
}

std::string_view graph_shader_input_label(const PropertyGraphNode& node, std::size_t port) {
    const auto* type = graph_shader_type(node.kind);
    const auto count = graph_native_input_count(node.kind);
    if (!type) {
        return {};
    }
    if (port < count) {
        // The socket's name only: its type and space are what every 3D artist expects (a
        // texture's Vector reads UV or a position by its Projection, 5.5).
        if (graph_shader_texture(node.kind) || node.kind == K::shader_mapping ||
            graph_shader_procedural_texture(node.kind) || (node.kind == K::shader_flakes && port == 0)) {
            return "Vector";
        }
        if (node.kind == K::shader_output && port == 1) {
            return "Coat Normal";
        }
        return node.kind == K::shader_noise ? "Position" : "Normal";
    }
    const auto index = port - count;
    return index < type->properties.size() ? std::string_view(type->properties[index].label) : std::string_view{};
}

std::span<const GraphShaderOutput> graph_shader_outputs(K kind) {
    using O = GraphShaderOutput;
    static constexpr std::array<O, 2> kView{{{"direction", "Direction", "Vector3"}, {"facing", "Facing", "Number"}}};
    static constexpr std::array<O, 2> kObject{{{"location", "Location", "Vector3"}, {"random", "Random", "Number"}}};
    static constexpr std::array<O, 7> kCoordinate{{{"generated", "Generated", "Vector3"},
                                                    {"normal", "Normal", "Vector3"},
                                                    {"uv", "UV", "Vec2D"},
                                                    {"object", "Object", "Vector3"},
                                                    {"camera", "Camera", "Vector3"},
                                                    {"window", "Window", "Vector3"},
                                                    {"reflection", "Reflection", "Vector3"}}};
    // Blender's Particle Info order, then Vecto's Remaining Life, Normalized Age and Speed.
    static constexpr std::array<O, 9> kParticle{{{"index", "Index", "Number"},
                                                  {"random", "Random", "Number"},
                                                  {"age", "Age", "Number"},
                                                  {"lifetime", "Lifetime", "Number"},
                                                  {"location", "Location", "Vector3"},
                                                  {"velocity", "Velocity", "Vector3"},
                                                  {"remaining_life", "Remaining Life", "Number"},
                                                  {"normalized_age", "Normalized Age", "Number"},
                                                  {"speed", "Speed", "Number"}}};
    // The Effectors' color first, then the clone's identity and its placement in the Cloner.
    static constexpr std::array<O, 13> kClone{{{"color", "Color", "Color"},
                                               {"opacity", "Opacity", "Number"},
                                               {"hue", "Hue", "Number"},
                                               {"saturation", "Saturation", "Number"},
                                               {"lightness", "Lightness", "Number"},
                                               {"value", "Value", "Number"},
                                               {"index", "Index", "Number"},
                                               {"count", "Count", "Number"},
                                               {"normalized_index", "Normalized Index", "Number"},
                                               {"random", "Random", "Number"},
                                               {"position", "Position", "Vector3"},
                                               {"rotation", "Rotation", "Vector3"},
                                               {"scale", "Scale", "Vector3"}}};
    static constexpr std::array<O, 14> kLightPath{{{"is_camera_ray", "Is Camera Ray", "Number"},
                                                   {"is_shadow_ray", "Is Shadow Ray", "Number"},
                                                   {"is_diffuse_ray", "Is Diffuse Ray", "Number"},
                                                   {"is_glossy_ray", "Is Glossy Ray", "Number"},
                                                   {"is_singular_ray", "Is Singular Ray", "Number"},
                                                   {"is_reflection_ray", "Is Reflection Ray", "Number"},
                                                   {"is_transmission_ray", "Is Transmission Ray", "Number"},
                                                   {"is_volume_scatter_ray", "Is Volume Scatter Ray", "Number"},
                                                   {"ray_length", "Ray Length", "Number"},
                                                   {"ray_depth", "Ray Depth", "Number"},
                                                   {"diffuse_depth", "Diffuse Depth", "Number"},
                                                   {"glossy_depth", "Glossy Depth", "Number"},
                                                   {"transparent_depth", "Transparent Depth", "Number"},
                                                   {"transmission_depth", "Transmission Depth", "Number"}}};
    static constexpr std::array<O, 2> kRamp{{{"color", "Color", "Color"}, {"alpha", "Alpha", "Number"}}};
    // Blender's Color and Alpha; one channel of a packed texture goes through Color Red / Green / Blue.
    static constexpr std::array<O, 2> kTexture{{{"color", "Color", "Color"}, {"alpha", "Alpha", "Number"}}};
    static constexpr std::array<O, 3> kCamera{
        {{"uv", "UV", "Vector3"}, {"inside", "Inside", "Number"}, {"facing", "Facing", "Number"}}};
    static constexpr std::array<O, 2> kLayer{{{"fresnel", "Fresnel", "Number"}, {"facing", "Facing", "Number"}}};
    static constexpr std::array<O, 2> kProcedural{{{"color", "Color", "Color"}, {"fac", "Fac", "Number"}}};
    static constexpr std::array<O, 4> kFlakes{{{"normal", "Normal", "Vector3"},
                                               {"mask", "Mask", "Number"},
                                               {"color", "Color", "Color"},
                                               {"random", "Random", "Number"}}};
    static constexpr std::array<O, 2> kWireframe{{{"color", "Color", "Color"}, {"fac", "Fac", "Number"}}};
    switch (kind) {
        case K::shader_view_direction: return kView;
        case K::shader_object_info: return kObject;
        case K::shader_texture_coordinate: return kCoordinate;
        case K::shader_particle_info: return kParticle;
        case K::shader_clone_info: return kClone;
        case K::shader_light_path: return kLightPath;
        case K::shader_gradient_ramp: return kRamp;
        case K::shader_image_texture:
        case K::shader_canvas_texture: return kTexture;
        case K::shader_camera_projection: return kCamera;
        case K::shader_layer_weight: return kLayer;
        case K::shader_checker_texture:
        case K::shader_brick_texture:
        case K::shader_gradient_texture: return kProcedural;
        case K::shader_flakes: return kFlakes;
        case K::shader_wireframe: return kWireframe;
        default: return {};
    }
}

std::optional<std::size_t> graph_shader_output_index(K kind, std::string_view socket) {
    if (!graph_shader_named_outputs(kind)) {
        return socket.empty() ? std::optional<std::size_t>{0} : std::nullopt;
    }
    const auto outputs = graph_shader_outputs(kind);
    const auto at = std::ranges::find(outputs, socket, &GraphShaderOutput::id);
    return at == outputs.end() ? std::nullopt : std::optional{std::size_t(at - outputs.begin())};
}

std::string_view graph_shader_output_type(const PropertyGraphNode& node, std::string_view socket) {
    if (graph_shader_named_outputs(node.kind)) {
        const auto index = graph_shader_output_index(node.kind, socket);
        return index ? graph_shader_outputs(node.kind)[*index].type : std::string_view{};
    }
    if (!socket.empty()) {
        return {};
    }
    switch (node.kind) {
        case K::shader_position:
        case K::shader_normal: return "Vector3";
        case K::shader_uv: return "Vec2D";
        case K::shader_ray_switch: return "Color";
        case K::shader_noise: return "Number";
        case K::shader_fresnel: return "Number";
        case K::shader_mapping: return "Vector3";
        case K::shader_normal_map:
        case K::shader_bump:
        case K::shader_bevel: return "Vector3";
        case K::shader_color:
        case K::shader_mix:
        case K::shader_levels:
        case K::shader_hue_saturation: return "Color";
        default: return {};
    }
}

const AnimationValue* graph_shader_value(const PropertyGraphNode& node, std::string_view property) {
    const auto* type = graph_shader_type(node.kind);
    if (!type) {
        return nullptr;
    }
    const auto at = std::ranges::find(type->properties, property, &NativeGraphProperty::id);
    if (at == type->properties.end()) {
        return nullptr;
    }
    const auto index = std::size_t(at - type->properties.begin());
    return index < node.native_values.size() ? &node.native_values[index] : nullptr;
}

bool set_graph_shader_value(PropertyGraphNode& node, std::string_view property, AnimationValue value) {
    const auto* type = graph_shader_type(node.kind);
    if (!type) {
        return false;
    }
    const auto at = std::ranges::find(type->properties, property, &NativeGraphProperty::id);
    const auto index = std::size_t(at - type->properties.begin());
    if (at == type->properties.end() || index >= node.native_values.size() || !valid_value(*at, value)) {
        return false;
    }
    node.native_values[index] = std::move(value);
    return true;
}

std::vector<GradientStop> default_shader_ramp() {
    GradientStop low;
    low.id = make_uuid_v7();
    low.offset = 0;
    low.color = linear(0, 0, 0);
    GradientStop high;
    high.id = make_uuid_v7();
    high.offset = 1;
    high.color = linear(1, 1, 1);
    return {low, high};
}

bool valid_shader_ramp(const std::vector<GradientStop>& stops) {
    if (stops.empty() || stops.size() > 64) {
        return false;
    }
    std::vector<std::uint32_t> ids;
    for (const auto& stop : stops) {
        if (stop.id.empty() || std::ranges::find(ids, stop.id.handle()) != ids.end() || !std::isfinite(stop.offset) || stop.offset < 0 ||
            stop.offset > 1 || !valid_color(stop.color) || !valid_gradient_stop_shape(stop)) {
            return false;
        }
        ids.push_back(stop.id.handle());
    }
    return true;
}

bool shader_graph_kind_legal(K kind) noexcept {
    if (graph_is_shader(kind)) {
        return true;
    }
    switch (kind) {
        case K::number:
        case K::time_frame:
        case K::time_seconds:
        case K::add:
        case K::subtract:
        case K::multiply:
        case K::divide:
        case K::minimum:
        case K::maximum:
        case K::absolute:
        case K::negate:
        case K::power:
        case K::square_root:
        case K::floor:
        case K::ceil:
        case K::round:
        case K::modulo:
        case K::sine:
        case K::cosine:
        case K::clamp:
        case K::lerp:
        case K::map_range:
        case K::degrees_to_radians:
        case K::radians_to_degrees:
        case K::color_red:
        case K::color_green:
        case K::color_blue:
        case K::color_alpha:
        case K::vector2:
        case K::vector_x:
        case K::vector_y:
        case K::vector3:
        case K::vector3_x:
        case K::vector3_y:
        case K::vector3_z:
        case K::equal:
        case K::less:
        case K::greater:
        case K::select:
        case K::noise:
        case K::sample_field:
        case K::curve_map:
        case K::vector_add:
        case K::vector_subtract:
        case K::vector_multiply:
        case K::vector_divide:
        case K::vector_cross:
        case K::vector_dot:
        case K::vector_distance:
        case K::vector_length:
        case K::vector_scale:
        case K::vector_normalize:
        case K::vector_reflect: return true;
        default: return false;
    }
}

bool valid_material_graph(const NodeGraphTag& graph) {
    std::size_t outputs = 0;
    for (const auto& node : graph.nodes) {
        if (!shader_graph_kind_legal(node.kind)) {
            return false;
        }
        if (graph_is_shader(node.kind) && !valid_graph_shader(node)) {
            return false;
        }
        // A wire from a node with several results names one of its output sockets.
        for (std::size_t port = 0; port < node.inputs.size(); ++port) {
            const auto* source = node.inputs[port] ? graph_node(graph, *node.inputs[port]) : nullptr;
            if (source && graph_shader_named_outputs(source->kind) &&
                !graph_shader_output_index(source->kind, graph_input_output(node, port))) {
                return false;
            }
        }
        outputs += node.kind == K::shader_output ? 1 : 0;
    }
    return outputs == 1 && graph.instance_tag.empty();
}

NodeGraphTag new_material_graph() {
    NodeGraphTag graph;
    graph.id = make_uuid_v7();
    graph.name = "Material";
    PropertyGraphNode output;
    output.id = make_uuid_v7();
    output.position = {600, 0};
    (void)configure_graph_shader(output, "shader_output");
    graph.nodes.push_back(std::move(output));
    return graph;
}

const PropertyGraphNode* shader_surface_output(const NodeGraphTag& graph) {
    const auto at = std::ranges::find(graph.nodes, K::shader_output, &PropertyGraphNode::kind);
    return at == graph.nodes.end() ? nullptr : &*at;
}

}  // namespace vecto::core
