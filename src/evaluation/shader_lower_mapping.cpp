// Mapping and Camera Projection lowering of compile_shader_graph (docs/features/shader-graph.md
// 5.5). Both lower to existing instructions; a setting that is the same at every point folds
// into pool rows, a wired per-point value runs the same instructions per point.

#include "shader_graph_compiler_internal.hpp"

namespace vecto::core::shader_lowering {
namespace {

constexpr float kRadiansPerDegree = 0.017453292519943295f;

}  // namespace

Value Compiler::footprint_scale(const Value& coordinate) const {
    if (!coordinate.constant) {
        if (const auto found = footprint_scales_.find(coordinate.reg); found != footprint_scales_.end()) {
            return found->second;
        }
    }
    return constant_value(Type::number, 1);
}

// Mapping, with Blender's math. R is the Euler XYZ rotation (X first, then Y, then Z: Rz Ry Rx),
// applied as three dot products against its rows.
//   Point:   R (v * S) + L          Texture: R^T (v - L) / S
//   Vector:  R (v * S)              Normal:  normalize(R (v / S))
// Division by a zero Scale component gives 0, as Blender's safe division does.
Value Compiler::lower_mapping(const PropertyGraphNode& node) {
    const auto type = choice(node, "shader.mapping_type");
    const auto zero = constant_value(Type::number, 0);
    const auto uv0 = op(SG_OP_INPUT, Type::vec2, {}, SG_INPUT_UV0);
    const auto vector = input(node, 0, Type::vec3, uv0);
    const auto number = [&](std::string_view id) { return property(node, id, Type::number); };
    const auto triple = [&](std::string_view x, std::string_view y, std::string_view z) {
        return op(SG_OP_COMBINE, Type::vec3, {number(x), number(y), number(z), zero});
    };
    const auto multiply = [&](const Value& a, const Value& b) { return op(SG_OP_MULTIPLY, Type::number, {a, b}); };
    const auto add = [&](const Value& a, const Value& b) { return op(SG_OP_ADD, Type::number, {a, b}); };
    const auto subtract = [&](const Value& a, const Value& b) { return op(SG_OP_SUBTRACT, Type::number, {a, b}); };

    // The rotation's rows (Cycles' euler_to_transform).
    const auto angle = [&](std::string_view id) {
        return multiply(number(id), constant_value(Type::number, kRadiansPerDegree));
    };
    const auto ax = angle("shader.mapping_rotation_x");
    const auto ay = angle("shader.mapping_rotation_y");
    const auto az = angle("shader.mapping_rotation_z");
    const auto cx = op(SG_OP_COSINE, Type::number, {ax});
    const auto sx = op(SG_OP_SINE, Type::number, {ax});
    const auto cy = op(SG_OP_COSINE, Type::number, {ay});
    const auto sy = op(SG_OP_SINE, Type::number, {ay});
    const auto cz = op(SG_OP_COSINE, Type::number, {az});
    const auto sz = op(SG_OP_SINE, Type::number, {az});
    const auto sysx = multiply(sy, sx);
    const auto sycx = multiply(sy, cx);
    const auto r0 = op(SG_OP_COMBINE, Type::vec3,
                       {multiply(cy, cz), subtract(multiply(sysx, cz), multiply(cx, sz)),
                        add(multiply(sycx, cz), multiply(sx, sz)), zero});
    const auto r1 = op(SG_OP_COMBINE, Type::vec3,
                       {multiply(cy, sz), add(multiply(sysx, sz), multiply(cx, cz)),
                        subtract(multiply(sycx, sz), multiply(sx, cz)), zero});
    const auto r2 = op(SG_OP_COMBINE, Type::vec3,
                       {op(SG_OP_NEGATE, Type::number, {sy}), multiply(cy, sx), multiply(cy, cx), zero});
    const auto rotate = [&](const Value& v) {
        return op(SG_OP_COMBINE, Type::vec3,
                  {op(SG_OP_DOT, Type::number, {v, r0}), op(SG_OP_DOT, Type::number, {v, r1}),
                   op(SG_OP_DOT, Type::number, {v, r2}), zero});
    };
    // R^T v = r0 v.x + r1 v.y + r2 v.z.
    const auto rotate_back = [&](const Value& v) {
        const auto lane = [&](std::uint32_t index) {
            return op(SG_OP_SWIZZLE, Type::vec3, {v}, lanes(index, index, index, 3));
        };
        auto result = op(SG_OP_MULTIPLY, Type::vec3, {r0, lane(0)});
        result = op(SG_OP_MULTIPLY_ADD, Type::vec3, {r1, lane(1), result});
        return op(SG_OP_MULTIPLY_ADD, Type::vec3, {r2, lane(2), result});
    };

    const auto scale = triple("shader.mapping_scale_x", "shader.mapping_scale_y", "shader.mapping_scale_z");
    Value result;
    // How much faster the result changes than the Vector across the surface, for texture
    // filtering (8.2): the larger X/Y Scale for Point and Vector, its inverse for Texture.
    Value stretch = constant_value(Type::number, 1);
    const auto scale_x = op(SG_OP_ABS, Type::number, {op(SG_OP_SWIZZLE, Type::number, {scale}, lanes(0, 0, 0, 0))});
    const auto scale_y = op(SG_OP_ABS, Type::number, {op(SG_OP_SWIZZLE, Type::number, {scale}, lanes(1, 1, 1, 1))});
    if (type == "texture") {
        const auto location =
            triple("shader.mapping_location_x", "shader.mapping_location_y", "shader.mapping_location_z");
        const auto moved = rotate_back(op(SG_OP_SUBTRACT, Type::vec3, {vector, location}));
        result = op(SG_OP_DIVIDE, Type::vec3, {moved, scale});
        const auto one = constant_value(Type::number, 1);
        stretch = op(SG_OP_MAX, Type::number,
                     {op(SG_OP_DIVIDE, Type::number, {one, scale_x}), op(SG_OP_DIVIDE, Type::number, {one, scale_y})});
    } else if (type == "normal") {
        const auto divided = op(SG_OP_DIVIDE, Type::vec3, {vector, scale});
        result = op(SG_OP_NORMALIZE, Type::vec3, {rotate(divided)});
    } else {
        result = rotate(op(SG_OP_MULTIPLY, Type::vec3, {vector, scale}));
        if (type != "vector") {
            const auto location =
                triple("shader.mapping_location_x", "shader.mapping_location_y", "shader.mapping_location_z");
            result = op(SG_OP_ADD, Type::vec3, {result, location});
        }
        stretch = op(SG_OP_MAX, Type::number, {scale_x, scale_y});
    }
    // The result derives from the Vector's base coordinate, whatever the settings read.
    result.base = vector.base;
    if (!result.constant && type != "normal") {
        footprint_scales_.insert_or_assign(result.reg, op(SG_OP_MULTIPLY, Type::number, {footprint_scale(vector), stretch}));
    }
    return result;
}

// Camera Projection: the World point through the camera's view and lens (ShaderCameraInput,
// rows per frame in the pool). UV spans the camera's frame 0..1 with the origin top left;
// Inside is 1 in front of the camera within its frame; Facing is how directly the surface
// faces the camera (0..1), 0 behind it.
Value Compiler::lower_camera_projection(const PropertyGraphNode& node) {
    const auto output = output_;
    const ShaderCameraInput* found = nullptr;
    if (context_.cameras) {
        for (const auto& candidate : *context_.cameras) {
            if (candidate.node == node.id) {
                found = &candidate;
                break;
            }
        }
    }
    // The node warns once, however many of its outputs are wired.
    const auto warned = std::ranges::any_of(warnings_, [&](const ShaderGraphWarning& warning) {
        return warning.node == node.id && found && warning.text == found->warning;
    });
    if (found && !found->warning.empty() && !warned) {
        warnings_.push_back({node.id, found->warning});
    }
    if (!found || !found->valid) {
        return output == "uv" ? constant_value(Type::vec3, 0, 0, 0, 0) : constant_value(Type::number, 0);
    }
    const auto world = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_POSITION_WORLD);
    const auto zero = constant_value(Type::number, 0);
    const auto row = [](const std::array<float, 4>& values) {
        return constant_value(Type::color, values[0], values[1], values[2], values[3]);
    };
    // dot(row, (p, 1)).
    const auto project = [&](const std::array<float, 4>& values) {
        return op(SG_OP_ADD, Type::number,
                  {op(SG_OP_DOT, Type::number, {world, row(values)}), constant_value(Type::number, values[3])});
    };
    const auto depth = project(found->depth_row);
    const auto front = op(SG_OP_COMPARE, Type::number, {depth, zero}, SG_COMPARE_GREATER);
    if (output == "facing") {
        // Towards the camera: eye.xyz - p * eye.w.
        const auto eye = found->eye;
        const auto towards = op(SG_OP_MULTIPLY_ADD, Type::vec3,
                                {world, constant_value(Type::vec3, -eye[3], -eye[3], -eye[3], 0),
                                 constant_value(Type::vec3, eye[0], eye[1], eye[2], 0)});
        const auto normal = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_NORMAL);
        const auto facing = op(SG_OP_DOT, Type::number, {normal, op(SG_OP_NORMALIZE, Type::vec3, {towards})});
        return op(SG_OP_MULTIPLY, Type::number, {op(SG_OP_MAX, Type::number, {facing, zero}), front});
    }
    const auto w = project(found->w_row);
    const auto u = op(SG_OP_DIVIDE, Type::number, {project(found->u_row), w});
    const auto v = op(SG_OP_DIVIDE, Type::number, {project(found->v_row), w});
    if (output == "inside") {
        const auto half = constant_value(Type::number, 0.5f);
        const auto within = [&](const Value& value) {
            const auto distance = op(SG_OP_ABS, Type::number, {op(SG_OP_SUBTRACT, Type::number, {value, half})});
            return op(SG_OP_COMPARE, Type::number, {distance, half}, SG_COMPARE_LESS_EQUAL);
        };
        return op(SG_OP_MULTIPLY, Type::number,
                  {front, op(SG_OP_MULTIPLY, Type::number, {within(u), within(v)})});
    }
    auto uv = op(SG_OP_COMBINE, Type::vec3, {u, v, zero, zero});
    uv.base = SG_FOOTPRINT_POSITION;
    // d(UV)/d(document unit) at this point: the frame shrinks with depth in perspective.
    footprint_scales_.insert_or_assign(
        uv.reg, op(SG_OP_DIVIDE, Type::number,
                   {constant_value(Type::number, found->footprint), op(SG_OP_ABS, Type::number, {w})}));
    return uv;
}

}  // namespace vecto::core::shader_lowering
