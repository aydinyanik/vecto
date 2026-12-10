// Light Path and Ray Switch lowering of compile_shader_graph (docs/features/shader-graph.md 5.3):
// the ray that reached the shaded point, read from the SG_INPUT_RAY_* inputs. The path tracer
// supplies the real ray; rasterizers shade camera rays only (shader_program_opcodes.hpp).

#include "shader_graph_compiler_internal.hpp"

#include <algorithm>
#include <array>

namespace vecto::core::shader_lowering {
namespace {

// Light Path outputs in Blender's order: the eight ray flags (SG_RAY_* bit k for entry k), then
// the distance and the depths.
constexpr std::array<std::string_view, 8> kRayFlags{
    "is_camera_ray",  "is_shadow_ray",     "is_diffuse_ray",      "is_glossy_ray",
    "is_singular_ray", "is_reflection_ray", "is_transmission_ray", "is_volume_scatter_ray"};

}  // namespace

Value Compiler::lower_light_path(const PropertyGraphNode& node) {
    (void)node;
    const auto output = output_;
    const auto lane = [&](std::uint32_t input, std::uint32_t which) {
        return op(SG_OP_SWIZZLE, Type::number, {op(SG_OP_INPUT, Type::color, {}, input)},
                  lanes(which, which, which, which));
    };
    if (const auto at = std::ranges::find(kRayFlags, output); at != kRayFlags.end()) {
        // RAY_TYPE holds the SG_RAY_* bits as an exact integer: bit k is floor(bits / 2^k) mod 2.
        const auto bit = std::uint32_t(at - kRayFlags.begin());
        const auto scale = 1.0f / float(1u << bit);
        const auto bits = op(SG_OP_INPUT, Type::number, {}, SG_INPUT_RAY_TYPE);
        const auto shifted = op(SG_OP_FLOOR, Type::number,
                                {op(SG_OP_MULTIPLY, Type::number, {bits, constant_value(Type::number, scale)})});
        return op(SG_OP_MODULO, Type::number, {shifted, constant_value(Type::number, 2)});
    }
    if (output == "ray_length") {
        return lane(SG_INPUT_RAY_LENGTH, 0);
    }
    if (output == "transparent_depth") {
        return lane(SG_INPUT_RAY_LENGTH, 1);
    }
    if (output == "diffuse_depth") {
        return lane(SG_INPUT_RAY_DEPTH, 1);
    }
    if (output == "glossy_depth") {
        return lane(SG_INPUT_RAY_DEPTH, 2);
    }
    if (output == "transmission_depth") {
        return lane(SG_INPUT_RAY_DEPTH, 3);
    }
    return lane(SG_INPUT_RAY_DEPTH, 0);
}

Value Compiler::lower_ray_switch(const PropertyGraphNode& node) {
    // The ray flags four at a time: (Camera, Shadow, Diffuse, Glossy) and (Singular, Reflection,
    // Transmission, Volume Scatter), each lane floor(bits / 2^k) mod 2.
    const auto bits = op(SG_OP_INPUT, Type::color, {}, SG_INPUT_RAY_TYPE);
    const auto flags = [&](float first) {
        const auto scaled = op(SG_OP_MULTIPLY, Type::color,
                               {bits, constant_value(Type::color, first, first / 2, first / 4, first / 8)});
        return op(SG_OP_MODULO, Type::color,
                  {op(SG_OP_FLOOR, Type::color, {scaled}), constant_value(Type::color, 2, 2, 2, 2)});
    };
    const auto low = flags(1.0f);
    const auto high = flags(1.0f / 16.0f);
    const auto flag = [&](const Value& group, std::uint32_t which) {
        return op(SG_OP_SWIZZLE, Type::number, {group}, lanes(which, which, which, which));
    };
    const auto is_camera = flag(low, 0);
    const auto is_shadow = flag(low, 1);
    const auto is_diffuse = flag(low, 2);
    const auto is_glossy = flag(low, 3);
    const auto is_reflection = flag(high, 1);
    const auto is_transmission = flag(high, 2);
    // Applied from the lowest priority up, so the highest matching case wins:
    // Shadow > Camera > Transmission > Reflection (glossy or singular) > Diffuse > Default.
    auto result = property(node, "shader.ray_default", Type::color);
    const auto pick = [&](std::string_view id, const Value& when) {
        const auto value = property(node, id, Type::color);
        if (value.constant && result.constant && value.c == result.c) {
            return;  // The same value either way: no instruction.
        }
        result = op(SG_OP_SELECT, Type::color, {result, value, when});
    };
    pick("shader.ray_diffuse", is_diffuse);
    pick("shader.ray_reflection", op(SG_OP_MULTIPLY, Type::number, {is_glossy, is_reflection}));
    pick("shader.ray_transmission", is_transmission);
    pick("shader.ray_camera", is_camera);
    pick("shader.ray_shadow", is_shadow);
    return result;
}

}  // namespace vecto::core::shader_lowering
