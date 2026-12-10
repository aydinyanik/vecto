// Texture, Normal Map, Bump, Particle Info and Clone Info lowering of compile_shader_graph
// (docs/features/shader-graph.md 5.3-5.5).

#include "shader_graph_compiler_internal.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core::shader_lowering {

std::uint32_t Compiler::texture_slot(const PropertyGraphNode& node) {
    // Each distinct (source, interpretation, wrap) takes one slot; nodes reading a source the
    // same way share it (6.5).
    const auto wrap = [&](std::string_view id) {
        const auto mode = choice(node, id);
        return std::uint8_t(mode == "clamp" ? 1 : mode == "mirror" ? 2 : 0);
    };
    ShaderTextureSlot slot;
    slot.source = node.texture_source;
    slot.color = choice(node, kShaderInterpretation) != "data";
    slot.wrap_u = wrap(kShaderWrapU);
    slot.wrap_v = wrap(kShaderWrapV);
    if (node.kind == K::shader_image_texture && node.texture_source.kind == GraphTextureSourceKind::image) {
        slot.frame = sequence_number(node);
    }
    if (const auto found = std::ranges::find(textures_, slot); found != textures_.end()) {
        return std::uint32_t(found - textures_.begin());
    }
    if (textures_.size() >= SG_MAX_TEXTURES) {
        fail(node, "The graph reads more than " + std::to_string(SG_MAX_TEXTURES) +
                       " different textures; the texture limit is " + std::to_string(SG_MAX_TEXTURES) + ".");
    }
    textures_.push_back(std::move(slot));
    return std::uint32_t(textures_.size() - 1u);
}

// An Image Texture's whole-number timing setting: its stored value, or a wired value that is
// the same at every point, rounded.
std::int64_t Compiler::integer_setting(const PropertyGraphNode& node, std::string_view id) {
    const auto* stored = graph_shader_value(node, id);
    const auto* number = stored ? std::get_if<std::int64_t>(stored) : nullptr;
    if (!number) {
        fail(node, "Missing setting " + std::string(id) + ".");
    }
    const auto port = graph_property_port(node, id);
    // Unwired values stay exact; a float would round numbers above 2^24.
    if (!graph_input(node, port)) {
        return *number;
    }
    const auto value = input(node, port, Type::number, constant_value(Type::number, float(*number)), true);
    return std::int64_t(std::llround(double(value.c[0])));
}

// The file number an Image Texture shows this frame (texture_sequence.hpp).
std::int64_t Compiler::sequence_number(const PropertyGraphNode& node) {
    TextureSequenceSettings settings;
    const auto timing = choice(node, kShaderTiming);
    settings.timing = timing == "time"    ? TextureSequenceTiming::time
                    : timing == "range"   ? TextureSequenceTiming::range
                                          : TextureSequenceTiming::frame;
    settings.range_start = integer_setting(node, kShaderRangeStart);
    settings.range_end = integer_setting(node, kShaderRangeEnd);
    settings.loops = integer_setting(node, kShaderLoops);
    settings.frame_start = integer_setting(node, kShaderFrameStart);
    settings.frame_end = integer_setting(node, kShaderFrameEnd);
    settings.frame_rate = integer_setting(node, kShaderFrameRate);
    settings.start_offset = integer_setting(node, kShaderStartOffset);
    return texture_sequence_number(settings, context_.frame, context_.fps);
}

// The node's Scale, Rotation (degrees, about the origin) and Offset applied to a coordinate:
// uv' = R(rotation) * (uv * scale) + offset, as KHR_texture_transform orders them.
Value Compiler::transform_uv(const PropertyGraphNode& node, const Value& uv) {
    const auto zero = constant_value(Type::number, 0);
    const auto scale = op(SG_OP_COMBINE, Type::vec2,
                          {property(node, "shader.scale_u", Type::number), property(node, "shader.scale_v", Type::number),
                           zero, zero});
    const auto scaled = op(SG_OP_MULTIPLY, Type::vec2, {uv, scale});
    const auto radians = op(SG_OP_MULTIPLY, Type::number,
                            {property(node, "shader.rotation", Type::number), constant_value(Type::number, 0.017453292f)});
    const auto c = op(SG_OP_COSINE, Type::number, {radians});
    const auto s = op(SG_OP_SINE, Type::number, {radians});
    const auto x = op(SG_OP_SWIZZLE, Type::number, {scaled}, lanes(0, 0, 0, 0));
    const auto y = op(SG_OP_SWIZZLE, Type::number, {scaled}, lanes(1, 1, 1, 1));
    const auto u = op(SG_OP_SUBTRACT, Type::number,
                      {op(SG_OP_MULTIPLY, Type::number, {c, x}), op(SG_OP_MULTIPLY, Type::number, {s, y})});
    const auto v = op(SG_OP_MULTIPLY_ADD, Type::number, {s, x, op(SG_OP_MULTIPLY, Type::number, {c, y})});
    const auto rotated = op(SG_OP_COMBINE, Type::vec2, {u, v, zero, zero});
    const auto offset = op(SG_OP_COMBINE, Type::vec2,
                           {property(node, "shader.offset_u", Type::number),
                            property(node, "shader.offset_v", Type::number), zero, zero});
    auto result = op(SG_OP_ADD, Type::vec2, {rotated, offset});
    result.base = uv.base;
    return result;
}

Value Compiler::sample(std::uint32_t slot, const Value& coordinate, std::uint32_t footprint,
                       const Value& footprint_scale) {
    return op(SG_OP_TEXTURE, Type::color, {coordinate, footprint_scale}, slot | footprint << 4u);
}

// Image Texture and Canvas Texture (5.5). Projection, the node's mapping settings and the
// footprint class are lowered here; Triplanar is three samples and a blend (no instruction).
Value Compiler::lower_texture(const PropertyGraphNode& node) {
    const auto output = output_;
    if (node.texture_source.kind == GraphTextureSourceKind::none || context_.particles) {
        // No source chosen, or flat particles, which bind no Material textures (D10): the
        // neutral value, folded (opaque white).
        return output == "color" ? constant_value(Type::color, 1, 1, 1, 0) : constant_value(Type::number, 1);
    }
    // One sample serves both outputs (Color and Alpha).
    const auto sampled = shared(node, [&] { return sample_texture(node); });
    // Alpha travels as its own Number (5.1).
    if (output == "alpha") {
        return op(SG_OP_SWIZZLE, Type::number, {sampled}, lanes(3, 3, 3, 3));
    }
    return op(SG_OP_MULTIPLY, Type::color, {sampled, constant_value(Type::color, 1, 1, 1, 0)});
}

// The texture's sampled color at the node's projection.
Value Compiler::sample_texture(const PropertyGraphNode& node) {
    const auto slot = texture_slot(node);
    const auto projection = choice(node, kShaderProjection);
    // The footprint grows with the larger mapping scale (8.2). Planar and Triplanar repeat once
    // per 100 document pixels at Scale 1.
    const auto larger_scale = op(SG_OP_MAX, Type::number,
                                 {property(node, "shader.scale_u", Type::number),
                                  property(node, "shader.scale_v", Type::number)});
    const auto input_op = [&](std::uint32_t which, Type type) {
        return op(SG_OP_INPUT, type, {}, which);
    };
    const auto class_of = [](const Value& value, std::uint32_t fallback) {
        return value.base == kUnused ? fallback : value.base;
    };
    // A wired Mapping or Camera Projection stretches the footprint by how fast its coordinate
    // changes against the base coordinate (footprint_scale); other coordinates by 1.
    const auto stretched = [&](const Value& coordinate, const Value& scale) {
        if (coordinate.constant || !footprint_scales_.contains(coordinate.reg)) {
            return scale;
        }
        return op(SG_OP_MULTIPLY, Type::number, {scale, footprint_scale(coordinate)});
    };
    Value sampled;
    if (projection == "planar" || projection == "triplanar") {
        const auto position = input(node, 0, Type::vec3, input_op(SG_INPUT_POSITION_OBJECT, Type::vec3));
        const auto units = op(SG_OP_MULTIPLY, Type::vec3, {position, constant_value(Type::vec3, 0.01f, 0.01f, 0.01f, 0)});
        const auto scale =
            stretched(position, op(SG_OP_MULTIPLY, Type::number, {larger_scale, constant_value(Type::number, 0.01f)}));
        const auto footprint = class_of(position, SG_FOOTPRINT_POSITION);
        const auto plane = [&](std::uint32_t u, std::uint32_t v) {
            // Lanes 3 of a position are zero, so the coordinate's Z and W are too.
            auto coordinate = op(SG_OP_SWIZZLE, Type::vec2, {units}, lanes(u, v, 3, 3));
            coordinate.base = position.base;
            return sample(slot, transform_uv(node, coordinate), footprint, scale);
        };
        if (projection == "planar") {
            sampled = plane(0, 1);
        } else {
            // Weights from the Object-space normal: |n|^k with k = 1 / Blend, normalized.
            const auto normal = input_op(SG_INPUT_NORMAL_OBJECT, Type::vec3);
            const auto softness = op(SG_OP_MAX, Type::number,
                                     {property(node, "shader.blend", Type::number), constant_value(Type::number, 0.03f)});
            const auto exponent = op(SG_OP_DIVIDE, Type::number, {constant_value(Type::number, 1), softness});
            const auto weights = op(SG_OP_POWER, Type::vec3,
                                    {op(SG_OP_ABS, Type::vec3, {normal}), convert(exponent, Type::vec3, node, 0)});
            const auto wx = op(SG_OP_SWIZZLE, Type::number, {weights}, lanes(0, 0, 0, 0));
            const auto wy = op(SG_OP_SWIZZLE, Type::number, {weights}, lanes(1, 1, 1, 1));
            const auto wz = op(SG_OP_SWIZZLE, Type::number, {weights}, lanes(2, 2, 2, 2));
            const auto total = op(SG_OP_ADD, Type::number, {op(SG_OP_ADD, Type::number, {wx, wy}), wz});
            const auto weight = [&](const Value& w) {
                return convert(op(SG_OP_DIVIDE, Type::number, {w, total}), Type::color, node, 0);
            };
            // Document space: X right, Y down, Z away; each plane is seen along its axis.
            sampled = op(SG_OP_MULTIPLY, Type::color, {plane(2, 1), weight(wx)});
            sampled = op(SG_OP_MULTIPLY_ADD, Type::color, {plane(0, 2), weight(wy), sampled});
            sampled = op(SG_OP_MULTIPLY_ADD, Type::color, {plane(0, 1), weight(wz), sampled});
        }
    } else {
        const bool second = choice(node, "shader.uv_set") == "uv1";
        // A wired Vector's X and Y are the UV (Blender's Flat); transform_uv drops its Z.
        const auto uv = input(node, 0, Type::vec3, input_op(second ? SG_INPUT_UV1 : SG_INPUT_UV0, Type::vec2));
        const auto footprint = class_of(uv, second ? SG_FOOTPRINT_UV1 : SG_FOOTPRINT_UV0);
        sampled = sample(slot, transform_uv(node, uv), footprint, stretched(uv, larger_scale));
    }
    return sampled;
}

// Normal Map (5.4): a tangent-space normal (Data, 0..1) to World. Strength scales X and Y;
// DirectX flips Y. n = normalize(T x + B y + N z) with B = cross(N, T) * sign.
Value Compiler::lower_normal_map(const PropertyGraphNode& node) {
    // A Normal Map expects Data (8.1): a Color-interpreted texture wired straight in is a
    // warning on this node, not an error.
    const auto port = graph_property_port(node, "shader.normal_color");
    if (port < node.inputs.size() && node.inputs[port]) {
        const auto found = nodes_.find(node.inputs[port]->handle());
        if (found != nodes_.end() && graph_shader_texture(found->second->kind) &&
            choice(*found->second, kShaderInterpretation) == "color") {
            warnings_.push_back({node.id, "The texture wired into Color is read as Color; a normal map needs Data."});
        }
    }
    const auto color = property(node, "shader.normal_color", Type::color);
    auto tangent_normal = op(SG_OP_MULTIPLY_ADD, Type::vec3,
                             {color, constant_value(Type::vec3, 2, 2, 2, 0), constant_value(Type::vec3, -1, -1, -1, 0)});
    const auto strength = property(node, "shader.strength", Type::number);
    const float flip = choice(node, "shader.convention") == "directx" ? -1.0f : 1.0f;
    const auto factors = op(SG_OP_COMBINE, Type::vec3,
                            {strength, op(SG_OP_MULTIPLY, Type::number, {strength, constant_value(Type::number, flip)}),
                             constant_value(Type::number, 1), constant_value(Type::number, 0)});
    tangent_normal = op(SG_OP_MULTIPLY, Type::vec3, {tangent_normal, factors});
    const auto normal = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_NORMAL);
    const auto tangent = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_TANGENT);
    const auto sign = op(SG_OP_SWIZZLE, Type::vec3, {tangent}, lanes(3, 3, 3, 3));
    const auto bitangent = op(SG_OP_MULTIPLY, Type::vec3, {op(SG_OP_CROSS, Type::vec3, {normal, tangent}), sign});
    const auto component = [&](std::uint32_t lane) {
        return op(SG_OP_SWIZZLE, Type::vec3, {tangent_normal}, lanes(lane, lane, lane, lane));
    };
    auto world = op(SG_OP_MULTIPLY, Type::vec3, {tangent, component(0)});
    world = op(SG_OP_MULTIPLY_ADD, Type::vec3, {bitangent, component(1), world});
    world = op(SG_OP_MULTIPLY_ADD, Type::vec3, {normal, component(2), world});
    return op(SG_OP_NORMALIZE, Type::vec3, {world});
}

// A surface coordinate at the current Bump offset point: the input plus its delta
// (SG_INPUT_BUMP_*). UV deltas carry UV0 in xy and UV1 in zw; a Vec2D keeps a zero Z and W.
Value Compiler::bump_offset_input(std::uint32_t input, Type type) {
    const bool along_x = offset_ == 1u;
    const auto saved = std::exchange(offset_, 0u);
    const auto point = op(SG_OP_INPUT, type, {}, input);
    Value delta;
    if (input == SG_INPUT_POSITION_WORLD) {
        delta = op(SG_OP_INPUT, type, {}, along_x ? SG_INPUT_BUMP_DX_WORLD : SG_INPUT_BUMP_DY_WORLD);
    } else if (input == SG_INPUT_POSITION_OBJECT) {
        delta = op(SG_OP_INPUT, type, {}, along_x ? SG_INPUT_BUMP_DX_OBJECT : SG_INPUT_BUMP_DY_OBJECT);
    } else {
        delta = op(SG_OP_INPUT, type, {}, along_x ? SG_INPUT_BUMP_DX_UV : SG_INPUT_BUMP_DY_UV);
        if (input == SG_INPUT_UV1) {
            delta = op(SG_OP_SWIZZLE, type, {delta}, lanes(2, 3, 2, 3));
        }
        delta = op(SG_OP_MULTIPLY, type, {delta, constant_value(Type::vec2, 1, 1, 0, 0)});
    }
    auto result = op(SG_OP_ADD, type, {point, delta});
    result.base = point.base;
    offset_ = saved;
    return result;
}

// Bump (5.4, SG-007): Height is lowered three times, at the shading point and at the two
// offset points, and its surface gradient tilts the Normal input (Mikkelsen's bump mapping
// form). Distance is the document height of Height 1; Invert flips the relief;
// Strength blends from the input Normal. Zero offsets return the input Normal.
// Particle Info (5.3): the particle's state in a program compiled for particles; on anything
// else the stated defaults (D11): Location and Random are Object Info's, the rest 0.
Value Compiler::lower_particle_info(const PropertyGraphNode& node) {
    (void)node;
    const auto output = output_;
    const auto input_op = [&](std::uint32_t which, Type type) { return op(SG_OP_INPUT, type, {}, which); };
    if (!context_.particles && !context_.particle_surface) {
        if (output == "location") {
            return input_op(SG_INPUT_OBJECT_POSITION, Type::vec3);
        }
        if (output == "random") {
            return input_op(SG_INPUT_OBJECT_RANDOM, Type::number);
        }
        return output == "velocity" ? constant_value(Type::vec3, 0, 0, 0) : constant_value(Type::number, 0);
    }
    if (output == "location") {
        return input_op(context_.particle_surface ? SG_INPUT_PARTICLE_POSITION : SG_INPUT_POSITION_WORLD, Type::vec3);
    }
    if (output == "velocity") {
        return input_op(SG_INPUT_PARTICLE_VELOCITY, Type::vec3);
    }
    if (output == "speed") {
        return op(SG_OP_LENGTH, Type::number, {input_op(SG_INPUT_PARTICLE_VELOCITY, Type::vec3)});
    }
    if (output == "index") {
        return input_op(SG_INPUT_PARTICLE_ID, Type::number);
    }
    if (output == "random") {
        return input_op(SG_INPUT_PARTICLE_RANDOM, Type::number);
    }
    const auto age = input_op(SG_INPUT_PARTICLE_AGE, Type::number);
    if (output == "age") {
        return age;
    }
    const auto life = input_op(SG_INPUT_PARTICLE_LIFE, Type::number);
    if (output == "lifetime") {
        return life;
    }
    if (output == "remaining_life") {
        return op(SG_OP_MAX, Type::number, {op(SG_OP_SUBTRACT, Type::number, {life, age}), constant_value(Type::number, 0)});
    }
    // Normalized Age; a zero lifespan reads 0 (the safe divide).
    return op(SG_OP_DIVIDE, Type::number, {age, life});
}

// Clone Info (5.3): the shaded Cloner member's values, one SG_INPUT_CLONE channel per row; the
// renderers supply the defaults of an object outside any Cloner.
Value Compiler::lower_clone_info(const PropertyGraphNode& node) {
    (void)node;
    const auto output = output_;
    const auto channel = [&](std::uint32_t which, Type type) {
        return op(SG_OP_INPUT, type, {}, SG_INPUT_CLONE, which);
    };
    // One value of a channel, in every lane.
    const auto lane = [&](std::uint32_t which, std::uint32_t component) {
        return op(SG_OP_SWIZZLE, Type::number, {channel(which, Type::color)},
                  lanes(component, component, component, component));
    };
    if (output == "color") {
        // An opaque color like every other Color socket; Opacity is its own output.
        return op(SG_OP_MULTIPLY_ADD, Type::color,
                  {channel(SG_CLONE_COLOR, Type::color), constant_value(Type::color, 1, 1, 1, 0),
                   constant_value(Type::color, 0, 0, 0, 1)});
    }
    if (output == "position") {
        return channel(SG_CLONE_POSITION, Type::vec3);
    }
    if (output == "rotation") {
        return channel(SG_CLONE_ROTATION, Type::vec3);
    }
    if (output == "scale") {
        return channel(SG_CLONE_SCALE, Type::vec3);
    }
    struct Lane {
        std::string_view name;
        std::uint32_t channel, component;
    };
    static constexpr std::array<Lane, 9> kLanes{{{"opacity", SG_CLONE_COLOR, 3},
                                                 {"hue", SG_CLONE_SHIFT, 0},
                                                 {"saturation", SG_CLONE_SHIFT, 1},
                                                 {"lightness", SG_CLONE_SHIFT, 2},
                                                 {"value", SG_CLONE_SHIFT, 3},
                                                 {"index", SG_CLONE_IDENTITY, 0},
                                                 {"count", SG_CLONE_IDENTITY, 1},
                                                 {"normalized_index", SG_CLONE_IDENTITY, 2},
                                                 {"random", SG_CLONE_IDENTITY, 3}}};
    for (const auto& entry : kLanes) {
        if (output == entry.name) {
            return lane(entry.channel, entry.component);
        }
    }
    return constant_value(Type::number, 0);
}

Value Compiler::lower_bump(const PropertyGraphNode& node) {
    const auto normal = input(node, 0, Type::vec3, op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_NORMAL));
    const auto height = property(node, kShaderBumpHeight, Type::number);
    if (height.constant) {
        return normal;
    }
    const auto saved = offset_;
    offset_ = 1u;
    const auto height_x = property(node, kShaderBumpHeight, Type::number);
    offset_ = 2u;
    const auto height_y = property(node, kShaderBumpHeight, Type::number);
    offset_ = saved;

    const auto strength = property(node, kShaderBumpStrength, Type::number);
    auto distance = property(node, kShaderBumpDistance, Type::number);
    // Invert is a Boolean setting (Step when animated); a wire into it is not read.
    const auto* invert_value = graph_shader_value(node, kShaderBumpInvert);
    const auto* invert = invert_value ? std::get_if<bool>(invert_value) : nullptr;
    if (invert && *invert) {
        distance = op(SG_OP_NEGATE, Type::number, {distance});
    }
    const auto step_x = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_BUMP_DX_WORLD);
    const auto step_y = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_BUMP_DY_WORLD);
    // Rx = dPdy x N, Ry = N x dPdx, det = dPdx . Rx.
    const auto rx = op(SG_OP_CROSS, Type::vec3, {step_y, normal});
    const auto ry = op(SG_OP_CROSS, Type::vec3, {normal, step_x});
    const auto det = op(SG_OP_DOT, Type::number, {step_x, rx});
    const auto rise_x = op(SG_OP_SUBTRACT, Type::number, {height_x, height});
    const auto rise_y = op(SG_OP_SUBTRACT, Type::number, {height_y, height});
    auto gradient = op(SG_OP_MULTIPLY, Type::vec3, {rx, convert(rise_x, Type::vec3, node, 0)});
    gradient = op(SG_OP_MULTIPLY_ADD, Type::vec3, {ry, convert(rise_y, Type::vec3, node, 0), gradient});
    // bumped = normalize(|det| N - Distance * sign(det) * gradient)
    const auto lift = op(SG_OP_MULTIPLY, Type::number, {distance, op(SG_OP_SIGN, Type::number, {det})});
    const auto tilt = op(SG_OP_MULTIPLY, Type::vec3, {gradient, convert(lift, Type::vec3, node, 0)});
    const auto scaled = op(SG_OP_MULTIPLY, Type::vec3,
                           {normal, convert(op(SG_OP_ABS, Type::number, {det}), Type::vec3, node, 0)});
    auto bumped = op(SG_OP_NORMALIZE, Type::vec3, {op(SG_OP_SUBTRACT, Type::vec3, {scaled, tilt})});
    // Degenerate offsets (det 0) keep the input Normal.
    const auto usable = op(SG_OP_COMPARE, Type::number,
                           {op(SG_OP_ABS, Type::number, {det}), constant_value(Type::number, 0)}, SG_COMPARE_GREATER);
    bumped = op(SG_OP_SELECT, Type::vec3, {normal, bumped, usable});
    return op(SG_OP_NORMALIZE, Type::vec3, {op(SG_OP_LERP, Type::vec3, {normal, bumped, strength})});
}

}  // namespace vecto::core::shader_lowering
