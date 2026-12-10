// Fresnel, Layer Weight, Checker, Brick and Gradient Texture lowering of compile_shader_graph
// (docs/features/shader-graph.md 5.4, 5.5). Each follows Blender's Cycles node (svm_fresnel.h,
// svm_checker.h, svm_brick.h, svm_gradient.h) formula for formula; the spec's "Blender node
// batch 2026-11-25: procedural" block lists the departures.

#include "shader_graph_compiler_internal.hpp"

namespace vecto::core::shader_lowering {

namespace {

constexpr std::uint32_t kLaneX = lanes(0u, 0u, 0u, 0u);
constexpr std::uint32_t kLaneY = lanes(1u, 1u, 1u, 1u);

Value number(float value) {
    return constant_value(Type::number, value);
}

}  // namespace

// Fresnel and Layer Weight read the leading Normal socket; unconnected, the surface normal.
Value Compiler::shading_normal_input(const PropertyGraphNode& node) {
    return input(node, 0, Type::vec3, op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_NORMAL));
}

// Checker, Brick and Gradient Texture read the leading Vector socket; unconnected, Generated
// coordinates (the object's bounds mapped to 0..1), as in Blender.
Value Compiler::procedural_vector_input(const PropertyGraphNode& node) {
    return input(node, 0, Type::vec3, op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_GENERATED));
}

// Cycles' SD_BACKFACING: the eye sees the back of the surface. The geometric shading normal
// decides, never the Normal socket, as in Cycles.
Value Compiler::backfacing() {
    const auto normal = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_NORMAL);
    const auto view = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_VIEW_DIRECTION);
    const auto cosine = op(SG_OP_DOT, Type::number, {normal, view});
    return op(SG_OP_COMPARE, Type::number, {cosine, number(0)}, SG_COMPARE_LESS);
}

// Cycles' fresnel_dielectric_cos: the unpolarized reflectance of a dielectric with relative
// index `eta` at incidence cosine `cosine`; 1 under total internal reflection.
Value Compiler::fresnel_dielectric(const Value& cosine, const Value& eta) {
    const auto n = Type::number;
    const auto c = op(SG_OP_ABS, n, {cosine});
    const auto g_squared = op(SG_OP_ADD, n, {op(SG_OP_SUBTRACT, n, {op(SG_OP_MULTIPLY, n, {eta, eta}), number(1)}),
                                             op(SG_OP_MULTIPLY, n, {c, c})});
    const auto g = op(SG_OP_SQRT, n, {g_squared});
    const auto g_plus_c = op(SG_OP_ADD, n, {g, c});
    const auto g_minus_c = op(SG_OP_SUBTRACT, n, {g, c});
    const auto a = op(SG_OP_DIVIDE, n, {g_minus_c, g_plus_c});
    const auto b = op(SG_OP_DIVIDE, n,
                      {op(SG_OP_SUBTRACT, n, {op(SG_OP_MULTIPLY, n, {c, g_plus_c}), number(1)}),
                       op(SG_OP_ADD, n, {op(SG_OP_MULTIPLY, n, {c, g_minus_c}), number(1)})});
    const auto a_squared = op(SG_OP_MULTIPLY, n, {a, a});
    const auto b_term = op(SG_OP_MULTIPLY_ADD, n, {b, b, number(1)});
    const auto reflectance = op(SG_OP_MULTIPLY, n, {op(SG_OP_MULTIPLY, n, {a_squared, number(0.5f)}), b_term});
    const auto total_reflection = op(SG_OP_COMPARE, n, {g_squared, number(0)}, SG_COMPARE_LESS_EQUAL);
    return op(SG_OP_SELECT, n, {reflectance, number(1), total_reflection});
}

Value Compiler::lower_fresnel(const PropertyGraphNode& node) {
    const auto n = Type::number;
    const auto normal = shading_normal_input(node);
    const auto view = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_VIEW_DIRECTION);
    auto eta = op(SG_OP_MAX, n, {property(node, "shader.fresnel_ior", n), number(1.0e-5f)});
    // Seen from behind, the ray leaves the medium: the relative index inverts.
    eta = op(SG_OP_SELECT, n, {eta, op(SG_OP_DIVIDE, n, {number(1), eta}), backfacing()});
    return fresnel_dielectric(op(SG_OP_DOT, n, {view, normal}), eta);
}

Value Compiler::lower_layer_weight(const PropertyGraphNode& node) {
    const auto n = Type::number;
    const auto normal = shading_normal_input(node);
    const auto view = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_VIEW_DIRECTION);
    const auto blend = property(node, "shader.layer_blend", n);
    const auto cosine = op(SG_OP_DOT, n, {view, normal});
    if (output_ == "facing") {
        // 1 - |cos|^e, e = 2 Blend below 0.5 and 0.5 / (1 - Blend) above (1 at 0.5).
        const auto clamped = op(SG_OP_CLAMP, n, {blend, number(0), number(1.0f - 1.0e-5f)});
        const auto low = op(SG_OP_MULTIPLY, n, {clamped, number(2)});
        const auto high = op(SG_OP_DIVIDE, n, {number(0.5f), op(SG_OP_SUBTRACT, n, {number(1), clamped})});
        const auto below = op(SG_OP_COMPARE, n, {clamped, number(0.5f)}, SG_COMPARE_LESS);
        const auto exponent = op(SG_OP_SELECT, n, {high, low, below});
        const auto facing = op(SG_OP_POWER, n, {op(SG_OP_ABS, n, {cosine}), exponent});
        return op(SG_OP_SUBTRACT, n, {number(1), facing});
    }
    // Fresnel with eta = 1 / (1 - Blend); seen from behind, 1 - Blend (Cycles).
    const auto eta = op(SG_OP_MAX, n, {op(SG_OP_SUBTRACT, n, {number(1), blend}), number(1.0e-5f)});
    const auto relative = op(SG_OP_SELECT, n, {op(SG_OP_DIVIDE, n, {number(1), eta}), eta, backfacing()});
    return fresnel_dielectric(cosine, relative);
}

Value Compiler::lower_checker_texture(const PropertyGraphNode& node) {
    const auto n = Type::number;
    // The Color and Fac outputs share the cell parity.
    const auto fac = shared(node, [&] {
        const auto scale = property(node, "shader.checker_scale", Type::vec3);
        auto p = op(SG_OP_MULTIPLY, Type::vec3, {procedural_vector_input(node), scale});
        // Cycles avoids precision issues on unit coordinates the same way.
        p = op(SG_OP_MULTIPLY, Type::vec3,
               {op(SG_OP_ADD, Type::vec3, {p, constant_value(Type::vec3, 1.0e-6f, 1.0e-6f, 1.0e-6f, 0)}),
                constant_value(Type::vec3, 0.999999f, 0.999999f, 0.999999f, 0)});
        // ((x % 2 == y % 2) == z % 2) is the parity of floor(x) + floor(y) + floor(z).
        const auto cells = op(SG_OP_FLOOR, Type::vec3, {p});
        const auto sum = op(SG_OP_DOT, n, {cells, constant_value(Type::vec3, 1, 1, 1, 0)});
        return op(SG_OP_MULTIPLY, n, {op(SG_OP_FRACT, n, {op(SG_OP_MULTIPLY, n, {sum, number(0.5f)})}), number(2)});
    });
    if (output_ == "fac") {
        return fac;
    }
    const auto color1 = property(node, "shader.checker_color1", Type::color);
    const auto color2 = property(node, "shader.checker_color2", Type::color);
    return op(SG_OP_LERP, Type::color, {color2, color1, fac});
}

Value Compiler::lower_brick_texture(const PropertyGraphNode& node) {
    const auto n = Type::number;
    // The Color and Fac outputs share one SG_OP_BRICK.
    const auto bricks = shared(node, [&] {
        const auto scale = property(node, "shader.brick_scale", Type::vec3);
        const auto p = op(SG_OP_MULTIPLY, Type::vec3, {procedural_vector_input(node), scale});
        const auto offset_frequency = property(node, "shader.brick_offset_frequency", n);
        const auto zero = number(0);
        // Operands of SG_OP_BRICK (shader_program_opcodes.hpp).
        const auto a = op(SG_OP_MULTIPLY_ADD, Type::vec3,
                          {p, constant_value(Type::vec3, 1, 1, 1, 0),
                           op(SG_OP_COMBINE, Type::vec3, {zero, zero, zero, offset_frequency})});
        const auto b = op(SG_OP_COMBINE, Type::vec3,
                          {property(node, "shader.brick_mortar_size", n), property(node, "shader.brick_mortar_smooth", n),
                           property(node, "shader.brick_bias", n), property(node, "shader.brick_width", n)});
        const auto c = op(SG_OP_COMBINE, Type::vec3,
                          {property(node, "shader.brick_row_height", n), property(node, "shader.brick_offset", n),
                           property(node, "shader.brick_squash", n), property(node, "shader.brick_squash_frequency", n)});
        return op(SG_OP_BRICK, Type::vec3, {a, b, c});
    });
    const auto mortar = op(SG_OP_SWIZZLE, n, {bricks}, kLaneY);
    if (output_ == "fac") {
        return mortar;
    }
    const auto tint = op(SG_OP_SWIZZLE, n, {bricks}, kLaneX);
    const auto color1 = property(node, "shader.brick_color1", Type::color);
    const auto color2 = property(node, "shader.brick_color2", Type::color);
    const auto mortar_color = property(node, "shader.brick_mortar", Type::color);
    const auto brick = op(SG_OP_LERP, Type::color, {color1, color2, tint});
    return op(SG_OP_LERP, Type::color, {brick, mortar_color, mortar});
}

Value Compiler::lower_gradient_texture(const PropertyGraphNode& node) {
    const auto n = Type::number;
    const auto p = procedural_vector_input(node);
    const auto x = op(SG_OP_SWIZZLE, n, {p}, kLaneX);
    const auto type = choice(node, "shader.gradient_type");
    Value f;
    if (type == "quadratic") {
        const auto r = op(SG_OP_MAX, n, {x, number(0)});
        f = op(SG_OP_MULTIPLY, n, {r, r});
    } else if (type == "easing") {
        const auto r = op(SG_OP_CLAMP, n, {x, number(0), number(1)});
        const auto t = op(SG_OP_MULTIPLY, n, {r, r});
        // 3 t - 2 t r
        f = op(SG_OP_SUBTRACT, n, {op(SG_OP_MULTIPLY, n, {t, number(3)}),
                                    op(SG_OP_MULTIPLY, n, {op(SG_OP_MULTIPLY, n, {t, r}), number(2)})});
    } else if (type == "diagonal") {
        const auto y = op(SG_OP_SWIZZLE, n, {p}, kLaneY);
        f = op(SG_OP_MULTIPLY, n, {op(SG_OP_ADD, n, {x, y}), number(0.5f)});
    } else if (type == "radial") {
        const auto y = op(SG_OP_SWIZZLE, n, {p}, kLaneY);
        const auto angle = op(SG_OP_ARCTANGENT2, n, {y, x});
        f = op(SG_OP_MULTIPLY_ADD, n, {angle, number(0.15915494f), number(0.5f)});
    } else if (type == "spherical" || type == "quadratic_sphere") {
        // Biased so a unit-length vector gives exactly 0 (Cycles).
        const auto r = op(SG_OP_MAX, n, {op(SG_OP_SUBTRACT, n, {number(0.999999f), op(SG_OP_LENGTH, n, {p})}), number(0)});
        f = type == "spherical" ? r : op(SG_OP_MULTIPLY, n, {r, r});
    } else {
        f = x;
    }
    f = op(SG_OP_CLAMP, n, {f, number(0), number(1)});
    if (output_ == "fac") {
        return f;
    }
    return op(SG_OP_COMBINE, Type::color, {f, f, f, number(1)});
}

}  // namespace vecto::core::shader_lowering
