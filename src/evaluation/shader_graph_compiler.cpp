// compile_shader_graph (docs/features/shader-graph.md 6.8 steps 1-4): type checks, rates,
// constant folding and lowering of a Material graph. Emission is in shader_program_emit.cpp.

#include "shader_graph_compiler.hpp"
#include "shader_graph_compiler_internal.hpp"

#include "particles_3d_fields.hpp"

#include "vecto/core/color.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/material.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/shader_interpreter.hpp"
#include "vecto/core/texture_sequence.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace shader_lowering {

std::uint32_t Compiler::row(std::array<float, 4> values) {
    const auto index = std::uint32_t(pool_.size() / 4u);
    pool_.insert(pool_.end(), values.begin(), values.end());
    return index;
}

std::uint32_t Compiler::reg(const Value& value) {
    if (!value.constant) {
        return value.reg;
    }
    // Every constant use gets its own pool row in emission order, so the structure never
    // depends on a value (scrubbing rewrites rows in place).
    return op(SG_OP_LOAD, value.type, {}, row(value.c)).reg;
}

Value Compiler::op(std::uint32_t code, Type type, std::initializer_list<Value> operands, std::uint32_t imm,
                   std::uint32_t count) {
    if (code == SG_OP_INPUT && offset_ != 0u) {
        // Inside a Bump node's offset copy of its Height the surface coordinates move (SG-007).
        if (imm == SG_INPUT_POSITION_WORLD || imm == SG_INPUT_POSITION_OBJECT || imm == SG_INPUT_UV0 ||
            imm == SG_INPUT_UV1) {
            return bump_offset_input(imm, type);
        }
        // Texture Coordinate's derived inputs: the backend computes them at the offset point
        // the count names (SG_OP_INPUT, shader_program_opcodes.hpp).
        if (imm == SG_INPUT_GENERATED || imm == SG_INPUT_CAMERA || imm == SG_INPUT_WINDOW) {
            count = offset_;
        }
    }
    const bool foldable = code != SG_OP_LOAD && code != SG_OP_INPUT && code != SG_OP_TEXTURE && code != SG_OP_FIELD &&
                          std::ranges::all_of(operands, [](const Value& v) { return v.constant; });
    // A result derives from the first operand's base coordinate (8.2).
    std::uint32_t base = kUnused;
    for (const auto& operand : operands) {
        if (base == kUnused) {
            base = operand.base;
        }
    }
    if (code == SG_OP_INPUT) {
        base = imm == SG_INPUT_UV0 ? SG_FOOTPRINT_UV0
             : imm == SG_INPUT_UV1 ? SG_FOOTPRINT_UV1
             : imm == SG_INPUT_POSITION_WORLD || imm == SG_INPUT_POSITION_OBJECT ? SG_FOOTPRINT_POSITION
                                                                                   : kUnused;
    }
    if (foldable) {
        // Folding runs the interpreter itself, so a folded value equals the evaluated one.
        shader::ShaderValue values[4];
        std::size_t k = 0;
        for (const auto& operand : operands) {
            values[k++] = shader::ShaderValue{operand.c[0], operand.c[1], operand.c[2], operand.c[3]};
        }
        const shader::ShaderProgramView view{nullptr, 0, pool_.data(), std::uint32_t(pool_.size() / 4u)};
        const shader::ShaderInputs inputs{};
        const auto result = shader::detail::execute(view, code, imm, count, values[0], values[1], values[2],
                                                    values[3], inputs);
        return constant_value(type, result.x, result.y, result.z, result.w);
    }
    Instruction instruction;
    instruction.op = code;
    instruction.imm = imm;
    instruction.count = count;
    std::size_t k = 0;
    for (const auto& operand : operands) {
        instruction.operand[k++] = reg(operand);
    }
    // Common subexpressions (6.8 step 4): one evaluation however many outputs read it.
    // LOAD rows are unique per use, so loads never merge.
    std::string key;
    if (code != SG_OP_LOAD) {
        key = std::to_string(code) + ':' + std::to_string(imm) + ':' + std::to_string(count);
        for (const auto operand : instruction.operand) {
            key += ':' + std::to_string(operand);
        }
        if (const auto found = common_.find(key); found != common_.end()) {
            return Value{false, {}, found->second, type, base};
        }
    }
    instruction.dst = next_reg_++;
    code_.push_back(instruction);
    if (!key.empty()) {
        common_.emplace(key, instruction.dst);
    }
    return Value{false, {}, instruction.dst, type, base};
}

Value Compiler::convert(const Value& value, Type wanted, const PropertyGraphNode& node, std::size_t port) {
    if (value.type == wanted) {
        return value;
    }
    (void)node;
    (void)port;
    if (value.type == Type::number) {
        // Number to a vector or color repeats the value (5.1).
        Value result = value.constant ? constant_value(wanted, value.c[0], value.c[0], value.c[0], value.c[0])
                                      : op(SG_OP_SWIZZLE, wanted, {value}, 0u);
        if (wanted == Type::vec2) {
            result = op(SG_OP_MULTIPLY, wanted, {result, constant_value(Type::vec2, 1, 1, 0, 0)});
        }
        return result;
    }
    if (wanted == Type::number) {
        // Color to a number takes luminance; a vector its X.
        if (value.type == Type::color) {
            return op(SG_OP_LUMINANCE, Type::number, {value});
        }
        return op(SG_OP_SWIZZLE, Type::number, {value}, 0u);
    }
    if (wanted == Type::vec2) {
        return op(SG_OP_MULTIPLY, wanted, {value, constant_value(Type::vec2, 1, 1, 0, 0)});
    }
    // Vec2D, Vector3 and Color convert by component; Vec2D carries a zero Z.
    Value result = value;
    result.type = wanted;
    return result;
}

std::string_view Compiler::choice(const PropertyGraphNode& node, std::string_view id) const {
    const auto* value = graph_shader_value(node, id);
    const auto* text = value ? std::get_if<std::string>(value) : nullptr;
    return text ? std::string_view(*text) : std::string_view{};
}

Value Compiler::input(const PropertyGraphNode& node, std::size_t port, Type wanted, const Value& fallback,
                      bool frame_only) {
    if (port < node.inputs.size() && node.inputs[port]) {
        const auto found = nodes_.find(node.inputs[port]->handle());
        if (found == nodes_.end()) {
            fail(node, "A wire comes from a node that is not in this graph.");
        }
        const auto output = port < node.input_outputs.size() ? std::string_view(node.input_outputs[port]) : "";
        const auto value = lower(*found->second, output);
        if (frame_only && !value.constant) {
            fail(node, "This input takes one value per frame; a per-point value (Position, UV, Normal, "
                       "View Direction, Object Info or anything computed from them) cannot drive it.");
        }
        return convert(value, wanted, node, port);
    }
    return convert(fallback, wanted, node, port);
}

Value Compiler::property(const PropertyGraphNode& node, std::string_view id, Type wanted, bool frame_only) {
    const auto port = graph_property_port(node, id);
    const auto* stored = graph_shader_value(node, id);
    Value fallback;
    if (const auto* number = stored ? std::get_if<double>(stored) : nullptr) {
        fallback = constant_value(Type::number, float(*number));
    } else if (const auto* color = stored ? std::get_if<Color>(stored) : nullptr) {
        const auto linear = color_in_space(*color, ColorSpace::linear_srgb);
        fallback = constant_value(Type::color, float(linear.red), float(linear.green), float(linear.blue), 1.0f);
    } else {
        fail(node, "Missing setting " + std::string(id) + ".");
    }
    return input(node, port, wanted, fallback, frame_only);
}

Value Compiler::lower(const PropertyGraphNode& node, std::string_view output) {
    // A node with several results has one output socket per result (graph_shader_outputs);
    // every other node has one unnamed output, except Sample Field's Weight.
    std::size_t index = 0;
    if (graph_shader_named_outputs(node.kind)) {
        const auto found = graph_shader_output_index(node.kind, output);
        if (!found) {
            fail(node, output.empty() ? std::string("A wire from this node must name one of its outputs.")
                                      : "This node has no output '" + std::string(output) + "'.");
        }
        index = *found;
    } else if (!output.empty() && !(node.kind == K::sample_field && output == "weight")) {
        fail(node, "This node has one output; this wire names output '" + std::string(output) + "'.");
    }
    const auto key = std::uint64_t(node.id.handle()) << 8u | std::uint64_t(index) << 2u | offset_;
    if (const auto found = memo_.find(key); found != memo_.end()) {
        return found->second;
    }
    if (!visiting_.insert(key).second) {
        fail(node, "Cycle detected: a node's output feeds back into its own input.");
    }
    if (!shader_graph_kind_legal(node.kind)) {
        fail(node, std::string(graph_node_type(node.kind)->label) + " is not available in Material graphs.");
    }
    const auto saved_output = output_;
    output_ = graph_shader_named_outputs(node.kind) ? graph_shader_outputs(node.kind)[index].id : std::string_view{};
    Value value = graph_is_shader(node.kind) ? lower_shader(node) : lower_value(node);
    output_ = saved_output;
    visiting_.erase(key);
    memo_.emplace(key, value);
    return value;
}

Value Compiler::lower_shader(const PropertyGraphNode& node) {
    const auto input_op = [&](std::uint32_t which, Type type) { return op(SG_OP_INPUT, type, {}, which); };
    switch (node.kind) {
        case K::shader_position:
            return input_op(choice(node, "shader.space") == "object" ? SG_INPUT_POSITION_OBJECT : SG_INPUT_POSITION_WORLD,
                            Type::vec3);
        case K::shader_normal: return input_op(SG_INPUT_NORMAL, Type::vec3);
        case K::shader_uv: return input_op(choice(node, "shader.uv_set") == "uv1" ? SG_INPUT_UV1 : SG_INPUT_UV0, Type::vec2);
        case K::shader_view_direction:
            return output_ == "facing" ? input_op(SG_INPUT_FACING, Type::number)
                                       : input_op(SG_INPUT_VIEW_DIRECTION, Type::vec3);
        case K::shader_object_info:
            return output_ == "location" ? input_op(SG_INPUT_OBJECT_POSITION, Type::vec3)
                                         : input_op(SG_INPUT_OBJECT_RANDOM, Type::number);
        case K::shader_color: return property(node, "shader.value_color", Type::color);
        case K::shader_image_texture:
        case K::shader_canvas_texture: return lower_texture(node);
        case K::shader_mapping: return lower_mapping(node);
        case K::shader_camera_projection: return lower_camera_projection(node);
        case K::shader_normal_map: return lower_normal_map(node);
        case K::shader_bump: return lower_bump(node);
        case K::shader_flakes: return lower_flakes(node);
        case K::shader_bevel: return lower_bevel(node);
        case K::shader_particle_info: return lower_particle_info(node);
        case K::shader_clone_info: return lower_clone_info(node);
        case K::shader_light_path: return lower_light_path(node);
        case K::shader_ray_switch: return lower_ray_switch(node);
        case K::shader_texture_coordinate: return lower_texture_coordinate(node);
        case K::shader_wireframe: return lower_wireframe(node);
        case K::shader_fresnel: return lower_fresnel(node);
        case K::shader_layer_weight: return lower_layer_weight(node);
        case K::shader_checker_texture: return lower_checker_texture(node);
        case K::shader_brick_texture: return lower_brick_texture(node);
        case K::shader_gradient_texture: return lower_gradient_texture(node);
        case K::shader_mix: {
            const auto mode = choice(node, "shader.mix_mode");
            static constexpr std::array<std::string_view, 9> kModes{"mix", "add", "multiply", "screen", "overlay",
                                                                     "darken", "lighten", "difference", "subtract"};
            const auto at = std::ranges::find(kModes, mode);
            const auto a = property(node, "shader.color_a", Type::color);
            const auto b = property(node, "shader.color_b", Type::color);
            const auto factor = property(node, "shader.factor", Type::number);
            return op(SG_OP_BLEND, Type::color, {a, b, factor}, std::uint32_t(at - kModes.begin()));
        }
        case K::shader_gradient_ramp: {
            // One lookup serves the Color and Alpha outputs.
            const auto sampled = shared(node, [&] {
                auto stops = node.gradient_stops;
                std::ranges::stable_sort(stops, {}, &GradientStop::offset);
                const auto first = std::uint32_t(pool_.size() / 4u);
                for (const auto& stop : stops) {
                    const auto exponent = gradient_midpoint_exponent(stop.midpoint);
                    row({float(stop.offset), float(int(stop.interpolation)), float(exponent), 0.0f});
                    const auto c = color_in_space(stop.color, ColorSpace::linear_srgb);
                    row({float(c.red), float(c.green), float(c.blue), float(c.alpha)});
                }
                const auto factor = property(node, "shader.factor", Type::number);
                return op(SG_OP_RAMP, Type::color, {factor}, first, std::uint32_t(stops.size()));
            });
            if (output_ == "alpha") {
                // Alpha travels as its own Number (5.1).
                return op(SG_OP_SWIZZLE, Type::number, {sampled}, 3u | 3u << 2u | 3u << 4u | 3u << 6u);
            }
            return op(SG_OP_MULTIPLY, Type::color, {sampled, constant_value(Type::color, 1, 1, 1, 0)});
        }
        case K::shader_levels: {
            // The five values of the Levels FX: remap the input range, gamma, output range.
            const auto color = property(node, "shader.color", Type::color);
            const auto in_black = property(node, "shader.input_black", Type::number);
            const auto in_white = property(node, "shader.input_white", Type::number);
            const auto gamma = property(node, "shader.gamma", Type::number);
            const auto out_black = property(node, "shader.output_black", Type::number);
            const auto out_white = property(node, "shader.output_white", Type::number);
            const auto span = op(SG_OP_SUBTRACT, Type::number, {in_white, in_black});
            auto t = op(SG_OP_DIVIDE, Type::color, {op(SG_OP_SUBTRACT, Type::color, {color, convert(in_black, Type::color, node, 0)}),
                                                    convert(span, Type::color, node, 0)});
            t = op(SG_OP_CLAMP, Type::color, {t, constant_value(Type::color, 0, 0, 0, 0), constant_value(Type::color, 1, 1, 1, 1)});
            const auto inverse = op(SG_OP_DIVIDE, Type::number, {constant_value(Type::number, 1), gamma});
            t = op(SG_OP_POWER, Type::color, {t, convert(inverse, Type::color, node, 0)});
            // Per channel: LERP blends by one factor, so the output range is applied as t * span + black.
            const auto out_span = op(SG_OP_SUBTRACT, Type::number, {out_white, out_black});
            return op(SG_OP_MULTIPLY_ADD, Type::color, {t, convert(out_span, Type::color, node, 0),
                                                        convert(out_black, Type::color, node, 0)});
        }
        case K::shader_hue_saturation: {
            const auto color = property(node, "shader.color", Type::color);
            const auto hue = property(node, "shader.hue", Type::number);
            const auto saturation = property(node, "shader.saturation", Type::number);
            const auto value = property(node, "shader.value", Type::number);
            const auto factor = property(node, "shader.factor", Type::number);
            const auto hsv = op(SG_OP_RGB_TO_HSV, Type::color, {color});
            const auto shift = op(SG_OP_DIVIDE, Type::number, {hue, constant_value(Type::number, 360)});
            const auto offset = op(SG_OP_COMBINE, Type::color, {shift, constant_value(Type::number, 0),
                                                                constant_value(Type::number, 0), constant_value(Type::number, 0)});
            const auto scale = op(SG_OP_COMBINE, Type::color, {constant_value(Type::number, 1), saturation, value,
                                                               constant_value(Type::number, 1)});
            const auto adjusted = op(SG_OP_HSV_TO_RGB, Type::color,
                                     {op(SG_OP_MULTIPLY_ADD, Type::color, {hsv, scale, offset})});
            return op(SG_OP_LERP, Type::color, {color, adjusted, factor});
        }
        case K::shader_noise: {
            const auto position = input(node, 0, Type::vec3, op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_POSITION_WORLD));
            const auto size = property(node, "shader.size", Type::number, true);
            const auto detail = property(node, "shader.detail", Type::number, true);
            const auto roughness = property(node, "shader.noise_roughness", Type::number, true);
            const auto lacunarity = property(node, "shader.lacunarity", Type::number, true);
            const auto evolution = property(node, "shader.evolution", Type::number);
            const auto seed = property(node, "shader.seed", Type::number, true);
            const float scale = size.c[0] > 0 ? 1.0f / size.c[0] : 0.0f;
            const auto first = row({scale, std::floor(detail.c[0]), roughness.c[0], lacunarity.c[0]});
            row({0.0f, 0.0f, 0.0f, seed.c[0]});
            return op(SG_OP_NOISE, Type::number, {position, evolution}, first);
        }
        default: break;
    }
    fail(node, "This node cannot be used as a value.");
}

Value Compiler::lower_value(const PropertyGraphNode& node) {
    const auto number_input = [&](std::size_t port) {
        const double fallback = graph_boolean_input(node.kind, port) ? (node.boolean_values[port] ? 1.0 : 0.0)
                                                                     : node.input_values[port];
        return input(node, port, Type::number, constant_value(Type::number, float(fallback)));
    };
    const auto vector_input = [&](std::size_t port) {
        const auto point = node.vector_values[port];
        return input(node, port, Type::vec3, constant_value(Type::vec3, float(point.x), float(point.y), 0, 0));
    };
    const auto unary = [&](std::uint32_t code) { return op(code, Type::number, {number_input(0)}); };
    const auto binary = [&](std::uint32_t code) { return op(code, Type::number, {number_input(0), number_input(1)}); };
    switch (node.kind) {
        case K::number: return constant_value(Type::number, float(node.number));
        case K::time_seconds: return constant_value(Type::number, float(context_.seconds));
        case K::time_frame: return constant_value(Type::number, float(context_.frame));
        case K::add: return binary(SG_OP_ADD);
        case K::subtract: return binary(SG_OP_SUBTRACT);
        case K::multiply: return binary(SG_OP_MULTIPLY);
        case K::divide: return binary(SG_OP_DIVIDE);
        case K::minimum: return binary(SG_OP_MIN);
        case K::maximum: return binary(SG_OP_MAX);
        case K::power: return binary(SG_OP_POWER);
        case K::modulo: return binary(SG_OP_MODULO);
        case K::absolute: return unary(SG_OP_ABS);
        case K::negate: return unary(SG_OP_NEGATE);
        case K::square_root: return unary(SG_OP_SQRT);
        case K::floor: return unary(SG_OP_FLOOR);
        case K::ceil: return unary(SG_OP_CEIL);
        case K::round: return unary(SG_OP_ROUND);
        case K::sine: return unary(SG_OP_SINE);
        case K::cosine: return unary(SG_OP_COSINE);
        case K::degrees_to_radians:
            return op(SG_OP_MULTIPLY, Type::number, {number_input(0), constant_value(Type::number, 0.017453292f)});
        case K::radians_to_degrees:
            return op(SG_OP_MULTIPLY, Type::number, {number_input(0), constant_value(Type::number, 57.29577951f)});
        case K::clamp: return op(SG_OP_CLAMP, Type::number, {number_input(0), number_input(1), number_input(2)});
        case K::lerp: return op(SG_OP_LERP, Type::number, {number_input(0), number_input(1), number_input(2)});
        case K::map_range: {
            const auto value = number_input(0);
            const auto t = op(SG_OP_DIVIDE, Type::number, {op(SG_OP_SUBTRACT, Type::number, {value, number_input(1)}),
                                                           op(SG_OP_SUBTRACT, Type::number, {number_input(2), number_input(1)})});
            return op(SG_OP_LERP, Type::number, {number_input(3), number_input(4), t});
        }
        case K::curve_map: {
            const auto value = number_input(0);
            const auto in_min = number_input(1);
            const auto in_max = number_input(2);
            auto t = op(SG_OP_DIVIDE, Type::number, {op(SG_OP_SUBTRACT, Type::number, {value, in_min}),
                                                     op(SG_OP_SUBTRACT, Type::number, {in_max, in_min})});
            t = op(SG_OP_CLAMP, Type::number, {t, constant_value(Type::number, 0), constant_value(Type::number, 1)});
            if (!node.shape_profile.empty()) {
                auto points = node.shape_profile;
                std::ranges::stable_sort(points, {}, &SplineProfilePoint::position);
                const auto first = std::uint32_t(pool_.size() / 4u);
                for (const auto& point : points) {
                    row({float(point.position), float(point.value), float(point.in_handle.x), float(point.in_handle.y)});
                    row({float(point.out_handle.x), float(point.out_handle.y), 0.0f, 0.0f});
                }
                t = op(SG_OP_CURVE, Type::number, {t}, first, std::uint32_t(points.size()));
            }
            return op(SG_OP_LERP, Type::number, {number_input(3), number_input(4), t});
        }
        case K::color:
            return op(SG_OP_COMBINE, Type::color, {number_input(0), number_input(1), number_input(2), constant_value(Type::number, 1)});
        case K::color_red:
        case K::color_green:
        case K::color_blue:
        case K::color_alpha: {
            const auto color = input(node, 0, Type::color, constant_value(Type::color, 1, 1, 1, 1));
            const std::uint32_t lane = node.kind == K::color_red ? 0u : node.kind == K::color_green ? 1u
                                     : node.kind == K::color_blue ? 2u : 3u;
            return op(SG_OP_SWIZZLE, Type::number, {color}, lane | lane << 2u | lane << 4u | lane << 6u);
        }
        case K::vector2:
            return op(SG_OP_COMBINE, Type::vec2, {number_input(0), number_input(1), constant_value(Type::number, 0),
                                                  constant_value(Type::number, 0)});
        case K::vector3:
            return op(SG_OP_COMBINE, Type::vec3, {number_input(0), number_input(1), number_input(2),
                                                  constant_value(Type::number, 0)});
        case K::vector_x:
        case K::vector3_x: return op(SG_OP_SWIZZLE, Type::number, {vector_input(0)}, 0u);
        case K::vector_y:
        case K::vector3_y: return op(SG_OP_SWIZZLE, Type::number, {vector_input(0)}, 1u | 1u << 2u | 1u << 4u | 1u << 6u);
        case K::vector3_z: return op(SG_OP_SWIZZLE, Type::number, {vector_input(0)}, 2u | 2u << 2u | 2u << 4u | 2u << 6u);
        case K::equal: return op(SG_OP_COMPARE, Type::number, {number_input(0), number_input(1)}, SG_COMPARE_EQUAL);
        case K::less: return op(SG_OP_COMPARE, Type::number, {number_input(0), number_input(1)}, SG_COMPARE_LESS);
        case K::greater: return op(SG_OP_COMPARE, Type::number, {number_input(0), number_input(1)}, SG_COMPARE_GREATER);
        case K::select: {
            // Both sides are evaluated (6.2): no branching.
            return op(SG_OP_SELECT, Type::number, {number_input(2), number_input(1), number_input(0)});
        }
        case K::vector_add: return op(SG_OP_ADD, Type::vec3, {vector_input(0), vector_input(1)});
        case K::vector_subtract: return op(SG_OP_SUBTRACT, Type::vec3, {vector_input(0), vector_input(1)});
        case K::vector_multiply: return op(SG_OP_MULTIPLY, Type::vec3, {vector_input(0), vector_input(1)});
        case K::vector_divide: return op(SG_OP_DIVIDE, Type::vec3, {vector_input(0), vector_input(1)});
        case K::vector_cross: return op(SG_OP_CROSS, Type::vec3, {vector_input(0), vector_input(1)});
        case K::vector_dot: return op(SG_OP_DOT, Type::number, {vector_input(0), vector_input(1)});
        case K::vector_distance: return op(SG_OP_DISTANCE, Type::number, {vector_input(0), vector_input(1)});
        case K::vector_length: return op(SG_OP_LENGTH, Type::number, {vector_input(0)});
        case K::vector_normalize: return op(SG_OP_NORMALIZE, Type::vec3, {vector_input(0)});
        case K::vector_reflect: return op(SG_OP_REFLECT, Type::vec3, {vector_input(0), vector_input(1)});
        case K::vector_scale: return op(SG_OP_MULTIPLY, Type::vec3, {vector_input(0), number_input(3)});
        case K::noise: return lower_procedural_noise(node);
        case K::sample_field: return lower_sample_field(node);
        default: break;
    }
    fail(node, std::string(graph_node_type(node.kind)->label) + " is not available in Material graphs.");
}

// Sample Field (5.6): the referenced Field's stack, compiled for this frame by the caller
// (ShaderCompileContext::fields), read at the Position socket (default Position, World). The
// 2D Sample, Member and Random sockets of other graphs are unused.
Value Compiler::lower_sample_field(const PropertyGraphNode& node) {
    if (graph_input(node, 5)) {
        fail(node, "A wired Field is not read in Material graphs yet; choose the Field with the node's reference.");
    }
    const auto world = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_POSITION_WORLD);
    const auto position = input(node, 0, Type::vec3, world);
    const ShaderFieldInput* found = nullptr;
    if (context_.fields) {
        for (const auto& candidate : *context_.fields) {
            if (candidate.node == node.id) {
                found = &candidate;
                break;
            }
        }
    }
    if (found && !found->warning.empty()) {
        warnings_.push_back({node.id, found->warning});
    }
    if (!found || found->words.empty()) {
        return constant_value(Type::number, 0);
    }
    if (++field_programs_ > kMaximumFieldPrograms) {
        fail(node, "A Material graph reads at most " + std::to_string(kMaximumFieldPrograms) + " Fields.");
    }
    field_noises_ += found->noises.size();
    if (field_noises_ > kMaximumFieldNoises) {
        fail(node, "The Fields this Material reads hold more than " + std::to_string(kMaximumFieldNoises) +
                       " Noise sources.");
    }
    const auto offset = std::uint32_t(fields_.size());
    if (offset > 0xffffu) {
        fail(node, "The Fields this Material reads are too large for one program.");
    }
    fields_.insert(fields_.end(), found->words.begin(), found->words.end());
    // Noise records go to the pool, where both interpreters already read the volume families.
    for (const auto& noise : found->noises) {
        auto record = noise.record;
        record.resize((record.size() + 3u) / 4u * 4u, 0.0f);
        const auto first = std::uint32_t(pool_.size() / 4u);
        for (std::size_t i = 0; i < record.size(); i += 4) {
            row({record[i], record[i + 1], record[i + 2], record[i + 3]});
        }
        if (noise.word < found->words.size()) {
            fields_[offset + noise.word] = first;
        }
    }
    return op(SG_OP_FIELD, Type::number, {position}, offset);
}

// Procedural Noise (5.4): the node's canonical settings over the volume noise families. Unwired,
// it samples the position its Mapping names: the object's own frame (Object Space) or the World
// position (Canvas), 100 units to one noise unit as Noise Fields read 3D points, or the
// Generated coordinate (Object Bounds). A wired Position is read in noise units, so another
// Noise's -1..1 output spans two noise units and warps the pattern visibly. Ports 1-3 are the 3D
// Offset, Rotation and Scale (transform_noise_point), which replace the settings' 2D Offset,
// Rotation and Scale X/Y.
Value Compiler::lower_procedural_noise(const PropertyGraphNode& node) {
    Value point;
    if (graph_input(node, 0)) {
        point = input(node, 0, Type::vec3, constant_value(Type::vec3, 0, 0, 0, 0));
    } else if (node.noise.mapping == ScalarNoiseMapping::object_bounds) {
        // One noise unit across the object's bounds, as the 2D Object Bounds mapping.
        point = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_GENERATED);
    } else {
        // Object Space reads the object's own frame, so the pattern moves, turns and scales
        // with it (each clone carries its own copy); Canvas reads the World position.
        const bool object = node.noise.mapping == ScalarNoiseMapping::object_space;
        const auto position = op(SG_OP_INPUT, Type::vec3, {}, object ? SG_INPUT_POSITION_OBJECT : SG_INPUT_POSITION_WORLD);
        const auto unit = float(1.0 / kScalarNoiseObjectUnit);
        point = op(SG_OP_MULTIPLY, Type::vec3, {position, constant_value(Type::vec3, unit, unit, unit, 0)});
    }
    auto noise = node.noise;
    // A wired setting takes one value per frame, as it does on the CPU node.
    for (std::size_t port = 5; port < kGraphNoiseInputCount; ++port) {
        if (!graph_input(node, port)) {
            continue;
        }
        const auto value = input(node, port, Type::number, constant_value(Type::number, 0), true);
        if (!apply_noise_animation_value(noise, graph_noise_input_field(port), AnimationValue{double(value.c[0])})) {
            fail(node, "Noise parameter requires its declared type and a valid value.");
        }
    }
    normalize_sampled_noise(noise);
    // The 3D Mapping below replaces the 2D Offset, Rotation and Scale X/Y of the settings.
    noise.offset_x = 0;
    noise.offset_y = 0;
    noise.scale_x = 100;
    noise.scale_y = 100;
    noise.rotation = 0;
    const auto record = shader_noise_record(noise, context_.seconds);
    point = transform_noise_point(node, point, double(record[0]));
    // A wired Evolution replaces the automatic Speed clock.
    Value evolution;
    if (graph_input(node, 4)) {
        evolution = input(node, 4, Type::number, constant_value(Type::number, 0));
    } else {
        const double w = noise.use_w ? std::clamp(noise.w + noise.speed * context_.seconds, -1000000., 1000000.) : noise.w;
        evolution = constant_value(Type::number, float(w));
    }
    if (graph_noise_output_name(node.noise_output).empty()) {
        fail(node, "Invalid Noise output type.");
    }
    // The record of shader_noise_volume.hpp, written after the operands so its rows stay
    // contiguous. Its Evolution float is unused here: the instruction reads `evolution`.
    const auto first = std::uint32_t(pool_.size() / 4u);
    for (std::size_t i = 0; i < record.size(); i += 4) {
        row({record[i], record[i + 1], record[i + 2], record[i + 3]});
    }
    const auto axis = [&](std::uint32_t which) {
        const auto sample = op(SG_OP_SCALAR_NOISE, Type::number, {point, evolution}, first, which);
        if (!node.noise_normalize) {
            return sample;
        }
        const auto half = constant_value(Type::number, .5f);
        return op(SG_OP_MULTIPLY_ADD, Type::number, {sample, half, half});
    };
    if (node.noise_output == GraphNoiseOutput::vector2) {
        return op(SG_OP_COMBINE, Type::vec2, {axis(0), axis(1), constant_value(Type::number, 0), constant_value(Type::number, 0)});
    }
    if (node.noise_output == GraphNoiseOutput::vector3) {
        return op(SG_OP_COMBINE, Type::vec3, {axis(0), axis(1), axis(2), constant_value(Type::number, 0)});
    }
    return axis(0);
}

// The 3D Mapping of a Material Noise, mirroring the 2D convention of scalar_noise_lattice_point:
// lattice = R(p) / Scale * Frequency - Offset (Scale a factor). R turns about X, then Y, then Z by
// Rotation (degrees, right-handed: about Z, x' = cos x - sin y, y' = sin x + cos y, as the 2D
// Rotation). The record applies Frequency with zero offsets, so the Offset is divided by it here.
// Unwired sockets read node.noise_transform; wired ones are per-point Vector3 values. Identity
// constants emit nothing.
Value Compiler::transform_noise_point(const PropertyGraphNode& node, Value point, double frequency) {
    const auto& transform = node.noise_transform;
    const auto vector = [&](std::size_t port, const std::array<double, 3>& fallback) {
        return input(node, port, Type::vec3,
                     constant_value(Type::vec3, float(fallback[0]), float(fallback[1]), float(fallback[2]), 0));
    };
    const auto is_constant = [](const Value& value, float x) {
        return value.constant && value.c[0] == x && value.c[1] == x && value.c[2] == x;
    };
    const auto lane = [&](const Value& value, std::uint32_t index) {
        return op(SG_OP_SWIZZLE, Type::number, {value}, lanes(index, index, index, index));
    };

    const auto rotation = vector(2, transform.rotation);
    if (!is_constant(rotation, 0)) {
        constexpr double kRadians = 3.14159265358979323846 / 180.0;
        // Remainder first keeps large keyed turns exact, as scalar_noise_shape does.
        const bool authored = !graph_input(node, 2);
        const auto angle = [&](std::size_t axis) {
            const double degrees = authored ? transform.rotation[axis] : double(rotation.c[axis]);
            return float(std::remainder(degrees, 360.0) * kRadians);
        };
        const auto turn = rotation.constant
            ? constant_value(Type::vec3, angle(0), angle(1), angle(2), 0)
            : op(SG_OP_MULTIPLY, Type::vec3, {rotation, constant_value(Type::vec3, float(kRadians), float(kRadians), float(kRadians), 0)});
        const auto cosine = op(SG_OP_COSINE, Type::vec3, {turn});
        const auto sine = op(SG_OP_SINE, Type::vec3, {turn});
        auto x = lane(point, 0);
        auto y = lane(point, 1);
        auto z = lane(point, 2);
        // One plane turn: (a, b) -> (cos a - sin b, sin a + cos b).
        const auto turn_plane = [&](std::uint32_t axis, Value& a, Value& b) {
            if (rotation.constant && rotation.c[axis] == 0) {
                return;
            }
            const auto c = lane(cosine, axis);
            const auto s = lane(sine, axis);
            const auto turned_a = op(SG_OP_SUBTRACT, Type::number, {op(SG_OP_MULTIPLY, Type::number, {c, a}),
                                                                    op(SG_OP_MULTIPLY, Type::number, {s, b})});
            const auto turned_b = op(SG_OP_MULTIPLY_ADD, Type::number, {s, a, op(SG_OP_MULTIPLY, Type::number, {c, b})});
            a = turned_a;
            b = turned_b;
        };
        turn_plane(0, y, z);  // About X: y' = cos y - sin z, z' = sin y + cos z.
        turn_plane(1, z, x);  // About Y: z' = cos z - sin x, x' = sin z + cos x.
        turn_plane(2, x, y);  // About Z: the 2D Rotation.
        point = op(SG_OP_COMBINE, Type::vec3, {x, y, z, constant_value(Type::number, 0)});
    }

    const auto scale = vector(3, transform.scale);
    if (!is_constant(scale, 1)) {
        point = op(SG_OP_DIVIDE, Type::vec3, {point, scale});
    }

    const auto offset = vector(1, transform.offset);
    if (!is_constant(offset, 0)) {
        const auto reciprocal = float(1.0 / frequency);
        point = op(SG_OP_SUBTRACT, Type::vec3,
                   {point, op(SG_OP_MULTIPLY, Type::vec3, {offset, constant_value(Type::vec3, reciprocal, reciprocal, reciprocal, 0)})});
    }
    return point;
}

ShaderGraphResult Compiler::run() {
    ShaderGraphResult result;
    result.surface = new_surface_material();
    const auto* output = shader_surface_output(graph_);
    if (!output) {
        result.diagnostic = "The Material graph has no Surface Output.";
        return result;
    }
    try {
        std::array<Segment, SG_SEGMENT_COUNT> segments;
        for (auto& segment : segments) {
            segment.outputs.fill(kUnused);
        }
        const bool particles = context_.particles;
        auto& surface = result.surface;
        // Settings (4.5): select the Filament package and the render pass; never per point.
        const auto mode = choice(*output, kShaderAlphaMode);
        surface.alpha = mode == "mask" ? GltfAlpha::mask : mode == "blend" ? GltfAlpha::blend : GltfAlpha::opaque;
        const auto boolean = [&](std::string_view id) {
            const auto* value = graph_shader_value(*output, id);
            const auto* flag = value ? std::get_if<bool>(value) : nullptr;
            return flag && *flag;
        };
        surface.double_sided = boolean(kShaderDoubleSided);
        surface.unlit = boolean(kShaderUnlit);
        surface.shadow_catcher = boolean(kShaderShadowCatcher);
        if (const auto* value = graph_shader_value(*output, kShaderShadowsOnTransparent)) {
            if (const auto* flag = std::get_if<bool>(value)) {
                surface.shadows_on_transparent = *flag;
            }
        }
        surface.alpha_cutoff = property(*output, kShaderAlphaCutoff, Type::number, true).c[0];
        result.subsurface_radius = property(*output, kShaderSubsurfaceRadius, Type::number, true).c[0];
        surface.subsurface_radius = result.subsurface_radius;
        // OpenPBR layer settings: one value per frame each (graph_shader.hpp).
        const auto frame_number = [&](std::string_view id) {
            return property(*output, id, Type::number, true).c[0];
        };
        const auto frame_color = [&](std::string_view id) {
            const auto c = property(*output, id, Type::color, true).c;
            return std::array<float, 3>{c[0], c[1], c[2]};
        };
        surface.diffuse_roughness = frame_number(kShaderDiffuseRoughness);
        surface.specular = frame_number(kShaderSpecular);
        surface.specular_color = frame_color(kShaderSpecularColor);
        surface.coat_color = frame_color(kShaderCoatColor);
        surface.coat_roughness = frame_number(kShaderCoatRoughness);
        surface.coat_ior = frame_number(kShaderCoatIor);
        surface.coat_darkening = frame_number(kShaderCoatDarkening);
        surface.transmission_color = frame_color(kShaderTransmissionColor);
        surface.transmission_depth = frame_number(kShaderTransmissionDepth);
        surface.thin_film = frame_number(kShaderThinFilm);
        surface.thin_film_thickness = frame_number(kShaderThinFilmThickness);
        surface.thin_film_ior = frame_number(kShaderThinFilmIor);
        // A constant output goes to the fixed surface values; a varying one to the program. For
        // particles (5.8) only Base Color, Emission and Opacity are read, in the particle segment.
        const auto assign = [&](std::uint32_t slot, const Value& value, auto&& store) {
            if (value.constant) {
                store(value.c);
            } else if (!particles) {
                segments[SG_SEGMENT_SURFACE].outputs[slot] = value.reg;
            } else if (slot == SG_OUTPUT_BASE_COLOR || slot == SG_OUTPUT_EMISSION || slot == SG_OUTPUT_OPACITY) {
                segments[SG_SEGMENT_PARTICLE].outputs[slot] = value.reg;
            }
        };
        assign(SG_OUTPUT_BASE_COLOR, property(*output, kShaderBaseColor, Type::color),
               [&](auto c) { surface.base_color = {c[0], c[1], c[2], surface.base_color[3]}; });
        assign(SG_OUTPUT_METALLIC, property(*output, kShaderMetallic, Type::number), [&](auto c) { surface.metallic = c[0]; });
        assign(SG_OUTPUT_ROUGHNESS, property(*output, kShaderRoughness, Type::number), [&](auto c) { surface.roughness = c[0]; });
        assign(SG_OUTPUT_COAT, property(*output, kShaderCoat, Type::number), [&](auto c) { surface.coat = c[0]; });
        assign(SG_OUTPUT_TRANSMISSION, property(*output, kShaderTransmission, Type::number),
               [&](auto c) { surface.transmission = c[0]; });
        assign(SG_OUTPUT_SUBSURFACE, property(*output, kShaderSubsurface, Type::number),
               [&](auto c) { surface.subsurface_weight = c[0]; });
        assign(SG_OUTPUT_IOR, property(*output, kShaderIor, Type::number), [&](auto c) { surface.ior = c[0]; });
        const auto emission = op(SG_OP_MULTIPLY, Type::color, {property(*output, kShaderEmission, Type::color),
                                                               property(*output, kShaderEmissionStrength, Type::color)});
        assign(SG_OUTPUT_EMISSION, emission, [&](auto c) { surface.emissive = {c[0], c[1], c[2]}; });
        const auto opacity = property(*output, kShaderOpacity, Type::number);
        assign(SG_OUTPUT_OPACITY, opacity, [&](auto c) { surface.base_color[3] = c[0]; });
        if (!opacity.constant) {
            segments[SG_SEGMENT_OPACITY].outputs[SG_OUTPUT_OPACITY] = opacity.reg;
        }
        // Occlusion (SG-007): the Occlusion setting scales the map, used AO = 1 - s * (1 - map),
        // compiled into the occlusion output so the backends read it unchanged. At 0 % the map
        // is not lowered at all.
        surface.occlusion_strength = property(*output, kShaderOcclusionStrength, Type::number, true).c[0];
        if (surface.occlusion_strength != 0.0f && !particles) {
            const auto map = property(*output, kShaderOcclusion, Type::number);
            const auto one = constant_value(Type::number, 1);
            const auto darkening = op(SG_OP_SUBTRACT, Type::number, {one, map});
            const auto occlusion = op(SG_OP_SUBTRACT, Type::number,
                                      {one, op(SG_OP_MULTIPLY, Type::number,
                                               {constant_value(Type::number, surface.occlusion_strength), darkening})});
            if (!occlusion.constant || occlusion.c[0] != 1.0f) {
                segments[SG_SEGMENT_SURFACE].outputs[SG_OUTPUT_OCCLUSION] = reg(occlusion);
            }
        }
        if (output->inputs.size() > 0 && output->inputs[0] && !particles) {
            const auto normal = input(*output, 0, Type::vec3, constant_value(Type::vec3, 0, 0, 1, 0));
            segments[SG_SEGMENT_SURFACE].outputs[SG_OUTPUT_NORMAL] = reg(normal);
        }
        if (output->inputs.size() > 1 && output->inputs[1] && !particles) {
            const auto coat_normal = input(*output, 1, Type::vec3, constant_value(Type::vec3, 0, 0, 1, 0));
            segments[SG_SEGMENT_SURFACE].outputs[SG_OUTPUT_COAT_NORMAL] = reg(coat_normal);
        }
        // Displacement (SG-007): its own segment, run per micro-vertex of a diced mesh. Scale 0
        // turns it off (not lowered); a constant moves every base vertex by one offset.
        surface.displacement_scale = property(*output, kShaderDisplacementScale, Type::number, true).c[0];
        surface.displacement_midlevel = property(*output, kShaderDisplacementMidlevel, Type::number, true).c[0];
        if (surface.displacement_scale != 0.0f && !particles) {
            const auto displacement = property(*output, kShaderDisplacement, Type::number);
            if (displacement.constant) {
                surface.displacement_offset =
                    (displacement.c[0] - surface.displacement_midlevel) * surface.displacement_scale;
            } else {
                segments[SG_SEGMENT_DISPLACEMENT].outputs[SG_OUTPUT_DISPLACEMENT] = displacement.reg;
                warn_bevel_in_displacement(displacement.reg);
            }
        }
        const auto written = [](const Segment& segment) {
            return std::ranges::any_of(segment.outputs, [](auto r) { return r != kUnused; });
        };
        const bool varying = written(segments[SG_SEGMENT_SURFACE]) || written(segments[SG_SEGMENT_DISPLACEMENT]) ||
                             written(segments[SG_SEGMENT_PARTICLE]);
        if (!varying) {
            result.warnings = warnings_;
            return result;
        }
        auto program = std::make_shared<ShaderProgram>();
        program->subsurface_radius = result.subsurface_radius;
        program->textures = textures_;
        if (textures_.size() > SG_VIEWPORT_TEXTURES) {
            // D3: the viewport binds the first slots only.
            warnings_.push_back({output->id, "This Material reads " + std::to_string(textures_.size()) +
                                                 " textures; the viewport shows the first " +
                                                 std::to_string(SG_VIEWPORT_TEXTURES) +
                                                 " and the others as white. Renders show all of them."});
        }
        result.warnings = warnings_;
        if (auto error = shader_compile::emit_program(code_, segments, pool_, *program, fields_); !error.empty()) {
            result.diagnostic = std::move(error);
            result.node = output->id;
            return result;
        }
        const auto displacement_record = SG_HEADER_WORDS + SG_SEGMENT_DISPLACEMENT * SG_SEGMENT_WORDS;
        program->displaces = program->words[displacement_record + 1] != 0u;
        result.program.program = std::move(program);
    } catch (const Failure& failure) {
        result = ShaderGraphResult{};
        result.surface = fallback_surface_material(false);
        result.diagnostic = failure.text;
        result.node = failure.node;
    }
    return result;
}

}  // namespace shader_lowering

ShaderGraphResult compile_shader_graph(const NodeGraphTag& graph, const ShaderCompileContext& context) {
    using shader_lowering::Compiler;
    return Compiler(graph, context).run();
}

}  // namespace vecto::core
