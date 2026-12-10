// Flakes lowering (docs/features/shader-graph.md 5.4): car-paint platelets. One SG_OP_FLAKES
// instruction gives the platelet at the point (tilt in the tangent frame, Mask, Random); the
// Normal, Mask, Color and Random output sockets each pass on part of it.

#include "shader_graph_compiler_internal.hpp"

namespace vecto::core::shader_lowering {

namespace {

// Hue swing at Color Variation 1, as a share of the colour wheel (+-36 degrees), and the
// brightness swing (+-50 %).
constexpr float kHueSwing = 0.2f;
constexpr float kValueSwing = 1.0f;

}  // namespace

Value Compiler::lower_flakes(const PropertyGraphNode& node) {
    const auto output = output_;
    if (output == "color") {
        const auto variation = property(node, kShaderFlakesColorVariation, Type::number);
        if (variation.constant && variation.c[0] == 0.0f) {
            return property(node, kShaderFlakesColor, Type::color);
        }
    }
    // Every output reads the same platelet: one SG_OP_FLAKES however many are wired.
    const auto platelet = shared(node, [&] { return flakes_platelet(node); });
    return flakes_output(node, platelet, output);
}

// The SG_OP_FLAKES result at the point: (tilt X, tilt Y, Mask, Random).
Value Compiler::flakes_platelet(const PropertyGraphNode& node) {
    const auto input_op = [&](std::uint32_t which, Type type) { return op(SG_OP_INPUT, type, {}, which); };
    const auto point = input(node, 0, Type::vec3, input_op(SG_INPUT_POSITION_OBJECT, Type::vec3));

    // The shading footprint in the Vector's own units: the Vector lowered again one footprint
    // along surface directions X and Y (SG_INPUT_BUMP_*), as Bump lowers its Height. Inside a
    // Bump's offset copy the point already moves, so no footprint is taken there.
    Value footprint = constant_value(Type::number, 0);
    if (!point.constant && offset_ == 0u) {
        offset_ = 1u;
        const auto along_x = input(node, 0, Type::vec3, input_op(SG_INPUT_POSITION_OBJECT, Type::vec3));
        offset_ = 2u;
        const auto along_y = input(node, 0, Type::vec3, input_op(SG_INPUT_POSITION_OBJECT, Type::vec3));
        offset_ = 0u;
        const auto step_x = op(SG_OP_LENGTH, Type::number, {op(SG_OP_SUBTRACT, Type::vec3, {along_x, point})});
        const auto step_y = op(SG_OP_LENGTH, Type::number, {op(SG_OP_SUBTRACT, Type::vec3, {along_y, point})});
        footprint = op(SG_OP_MAX, Type::number, {step_x, step_y});
    }
    // a = (point, footprint).
    const auto footprint_lane = op(SG_OP_MULTIPLY, Type::color,
                                   {convert(footprint, Type::color, node, 0), constant_value(Type::color, 0, 0, 0, 1)});
    const auto packed = op(SG_OP_MULTIPLY_ADD, Type::color,
                           {point, constant_value(Type::color, 1, 1, 1, 0), footprint_lane});
    // b = (Size, Coverage, Orientation Randomness, 0), per point when wired.
    const auto size = property(node, kShaderFlakesSize, Type::number);
    const auto coverage = property(node, kShaderFlakesCoverage, Type::number);
    const auto spread = property(node, kShaderFlakesSpread, Type::number);
    const auto settings = op(SG_OP_COMBINE, Type::color, {size, coverage, spread, constant_value(Type::number, 0)});
    // Layers and Seed: one value per frame, in a pool row.
    const auto layers = property(node, kShaderFlakesLayers, Type::number, true);
    const auto seed = property(node, kShaderFlakesSeed, Type::number, true);
    return op(SG_OP_FLAKES, Type::color, {packed, settings}, row({layers.c[0], seed.c[0], 0, 0}));
}

// Output `output` of a Flakes node from its platelet.
Value Compiler::flakes_output(const PropertyGraphNode& node, const Value& platelet, std::string_view output) {
    const auto input_op = [&](std::uint32_t which, Type type) { return op(SG_OP_INPUT, type, {}, which); };
    const auto lane = [&](std::uint32_t index, Type type = Type::number) {
        return op(SG_OP_SWIZZLE, type, {platelet}, lanes(index, index, index, index));
    };
    if (output == "mask") {
        return lane(2u);
    }
    if (output == "random") {
        return lane(3u);
    }
    if (output == "color") {
        // Flake Color with a per-platelet hue and brightness jitter drawn from Random.
        const auto color = property(node, kShaderFlakesColor, Type::color);
        const auto variation = property(node, kShaderFlakesColorVariation, Type::number);
        const auto random = lane(3u, Type::color);
        const auto draw = [&](float salt) {
            const auto key = op(SG_OP_MULTIPLY_ADD, Type::color,
                                {random, constant_value(Type::color, 1, 0, 0, 0), constant_value(Type::color, 0, salt, 0, 0)});
            // -0.5..0.5
            return op(SG_OP_SUBTRACT, Type::number, {op(SG_OP_HASH, Type::number, {key}), constant_value(Type::number, 0.5f)});
        };
        const auto hue = op(SG_OP_MULTIPLY, Type::number,
                            {draw(1.0f), op(SG_OP_MULTIPLY, Type::number, {variation, constant_value(Type::number, kHueSwing)})});
        const auto brightness = op(SG_OP_MULTIPLY_ADD, Type::number,
                                   {draw(2.0f), op(SG_OP_MULTIPLY, Type::number, {variation, constant_value(Type::number, kValueSwing)}),
                                    constant_value(Type::number, 1)});
        const auto shift = op(SG_OP_MULTIPLY, Type::color,
                              {convert(hue, Type::color, node, 0), constant_value(Type::color, 1, 0, 0, 0)});
        const auto hsv = op(SG_OP_ADD, Type::color, {op(SG_OP_RGB_TO_HSV, Type::color, {color}), shift});
        const auto shifted = op(SG_OP_HSV_TO_RGB, Type::color, {hsv});
        return op(SG_OP_MULTIPLY, Type::color, {shifted, convert(brightness, Type::color, node, 0)});
    }

    // Normal (World): the tangent-frame tilt around the incoming Normal. The frame's X is the
    // surface tangent made perpendicular to the Normal, so platelets keep their tilt as the
    // object moves; where it has no tangent (flat particles) the Normal passes unchanged.
    const auto normal = op(SG_OP_NORMALIZE, Type::vec3,
                           {input(node, 1, Type::vec3, input_op(SG_INPUT_NORMAL, Type::vec3))});
    const auto tangent = input_op(SG_INPUT_TANGENT, Type::vec3);
    const auto along = op(SG_OP_DOT, Type::number, {normal, tangent});
    const auto across = op(SG_OP_NORMALIZE, Type::vec3,
                           {op(SG_OP_SUBTRACT, Type::vec3,
                               {tangent, op(SG_OP_MULTIPLY, Type::vec3, {normal, convert(along, Type::vec3, node, 0)})})});
    const auto bitangent = op(SG_OP_CROSS, Type::vec3, {normal, across});
    const auto planar = op(SG_OP_MULTIPLY, Type::vec3, {platelet, constant_value(Type::vec3, 1, 1, 0, 0)});
    const auto lift = op(SG_OP_SQRT, Type::number,
                         {op(SG_OP_SUBTRACT, Type::number,
                             {constant_value(Type::number, 1), op(SG_OP_DOT, Type::number, {planar, planar})})});
    auto tilted = op(SG_OP_MULTIPLY, Type::vec3, {across, lane(0u, Type::vec3)});
    tilted = op(SG_OP_MULTIPLY_ADD, Type::vec3, {bitangent, lane(1u, Type::vec3), tilted});
    tilted = op(SG_OP_MULTIPLY_ADD, Type::vec3, {normal, convert(lift, Type::vec3, node, 0), tilted});
    return op(SG_OP_NORMALIZE, Type::vec3, {tilted});
}

}  // namespace vecto::core::shader_lowering
