#pragma once

// Internal to compile_shader_graph (docs/features/shader-graph.md 6.8): the lowering Compiler
// shared by shader_graph_compiler.cpp and the per-family lowering files
// (shader_lower_*.cpp). Not a public header.

#include "shader_graph_compiler.hpp"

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

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core::shader_lowering {


using K = PropertyGraphNodeKind;
using shader_compile::Instruction;
using shader_compile::Segment;

constexpr std::uint32_t kUnused = ~0u;
// Limits of 6.7.
constexpr std::size_t kMaximumFieldPrograms = 8;
constexpr std::size_t kMaximumFieldNoises = 8;

enum class Type { number, vec2, vec3, color };

// A value during lowering: a folded constant (one value per frame) or a virtual register
// holding a per-point value.
struct Value final {
    bool constant{true};
    std::array<float, 4> c{};
    std::uint32_t reg{kUnused};
    Type type{Type::number};
    // The footprint class (8.2) of the base coordinate this value derives from; kUnused when
    // it reads none of UV0, UV1 or a position.
    std::uint32_t base{kUnused};
};

inline Value constant_value(Type type, float x, float y = 0, float z = 0, float w = 0) {
    return Value{true, {x, y, z, w}, kUnused, type};
}

// Swizzle immediates: two bits per output lane.
constexpr std::uint32_t lanes(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w) {
    return x | y << 2u | z << 4u | w << 6u;
}

struct Failure final {
    std::string text;
    Uuid node;
};

class Compiler final {
public:
    Compiler(const NodeGraphTag& graph, const ShaderCompileContext& context) : graph_(graph), context_(context) {
        for (const auto& node : graph.nodes) {
            nodes_.emplace(node.id.handle(), &node);
        }
    }

    ShaderGraphResult run();

private:
    // Lowering.
    Value lower(const PropertyGraphNode&, std::string_view output);
    Value lower_shader(const PropertyGraphNode&);
    Value lower_value(const PropertyGraphNode&);
    Value lower_texture(const PropertyGraphNode&);
    Value sample_texture(const PropertyGraphNode&);
    Value lower_normal_map(const PropertyGraphNode&);
    Value lower_bump(const PropertyGraphNode&);
    Value lower_flakes(const PropertyGraphNode&);
    Value flakes_platelet(const PropertyGraphNode&);
    Value flakes_output(const PropertyGraphNode&, const Value& platelet, std::string_view output);
    // Bevel (shader_lower_bevel.cpp): SG_OP_BEVEL, and the warning when Displacement reads one.
    Value lower_bevel(const PropertyGraphNode&);
    void warn_bevel_in_displacement(std::uint32_t displacement_reg);
    Value lower_particle_info(const PropertyGraphNode&);
    Value lower_clone_info(const PropertyGraphNode&);
    Value lower_light_path(const PropertyGraphNode&);
    Value lower_ray_switch(const PropertyGraphNode&);
    // Texture Coordinate (5.3, shader_lower_coordinates.cpp).
    Value lower_texture_coordinate(const PropertyGraphNode&);
    // Wireframe (5.3, shader_lower_wireframe.cpp).
    Value lower_wireframe(const PropertyGraphNode&);
    // Fresnel, Layer Weight, Checker, Brick and Gradient Texture (shader_lower_procedural.cpp).
    Value lower_fresnel(const PropertyGraphNode&);
    Value lower_layer_weight(const PropertyGraphNode&);
    Value lower_checker_texture(const PropertyGraphNode&);
    Value lower_brick_texture(const PropertyGraphNode&);
    Value lower_gradient_texture(const PropertyGraphNode&);
    Value shading_normal_input(const PropertyGraphNode&);
    Value procedural_vector_input(const PropertyGraphNode&);
    Value backfacing();
    Value fresnel_dielectric(const Value& cosine, const Value& eta);
    Value bump_offset_input(std::uint32_t input, Type type);
    Value lower_procedural_noise(const PropertyGraphNode&);
    Value transform_noise_point(const PropertyGraphNode&, Value point, double frequency);
    Value lower_sample_field(const PropertyGraphNode&);
    Value sample(std::uint32_t slot, const Value& coordinate, std::uint32_t footprint, const Value& footprint_scale);
    Value transform_uv(const PropertyGraphNode&, const Value& uv);
    // Mapping and Camera Projection (5.5, shader_lower_mapping.cpp).
    Value lower_mapping(const PropertyGraphNode&);
    Value lower_camera_projection(const PropertyGraphNode&);
    // The footprint scale (8.2) a per-point coordinate carries from a Mapping or Camera
    // Projection that produced it: d(coordinate)/d(base coordinate); 1 for any other value.
    Value footprint_scale(const Value& coordinate) const;
    std::uint32_t texture_slot(const PropertyGraphNode&);
    std::int64_t integer_setting(const PropertyGraphNode&, std::string_view id);
    std::int64_t sequence_number(const PropertyGraphNode&);
    Value input(const PropertyGraphNode&, std::size_t port, Type wanted, const Value& fallback, bool frame_only = false);
    Value property(const PropertyGraphNode&, std::string_view id, Type wanted, bool frame_only = false);
    std::string_view choice(const PropertyGraphNode&, std::string_view id) const;
    Value convert(const Value&, Type wanted, const PropertyGraphNode&, std::size_t port);

    // A value the outputs of one node share (a texture sample, a ramp lookup): lowered once per
    // node and offset_, by whichever output asks first. op() alone cannot merge it, since every
    // constant use gets its own pool row.
    template <class Make>
    Value shared(const PropertyGraphNode& node, Make&& make) {
        const auto key = std::uint64_t(node.id.handle()) << 2u | offset_;
        if (const auto found = shared_.find(key); found != shared_.end()) {
            return found->second;
        }
        const auto value = make();
        shared_.emplace(key, value);
        return value;
    }

    // Emission helpers.
    Value op(std::uint32_t code, Type type, std::initializer_list<Value> operands, std::uint32_t imm = 0,
             std::uint32_t count = 0);
    std::uint32_t reg(const Value&);
    std::uint32_t row(std::array<float, 4> values);
    [[noreturn]] void fail(const PropertyGraphNode& node, std::string text) const {
        throw Failure{std::move(text), node.id};
    }

    const NodeGraphTag& graph_;
    ShaderCompileContext context_;
    std::unordered_map<std::uint32_t, const PropertyGraphNode*> nodes_;
    // Keyed by node handle, output socket and offset_, so each output of a node with several
    // results and a Bump node's offset copies lower separately. Outputs sharing work still
    // emit it once: op() merges common subexpressions.
    std::unordered_map<std::uint64_t, Value> memo_;
    std::unordered_set<std::uint64_t> visiting_;
    // The output socket the node being lowered is asked for (graph_shader_outputs id; empty
    // for a single-output node). lower() sets it and restores it after each nested lowering.
    std::string_view output_;
    // shared()'s values, by node handle and offset_.
    std::unordered_map<std::uint64_t, Value> shared_;
    // Where a Bump node's Height is being lowered: 0 at the shading point, 1 and 2 at the
    // offset points along surface directions X and Y (SG_INPUT_BUMP_*).
    std::uint32_t offset_{0};
    std::vector<Instruction> code_;
    std::vector<float> pool_;
    std::unordered_map<std::string, std::uint32_t> common_;
    std::vector<ShaderTextureSlot> textures_;
    // footprint_scale's record, by the coordinate's virtual register.
    std::unordered_map<std::uint32_t, Value> footprint_scales_;
    // The fields part (6.6) and how many Field programs and Field noise records it holds.
    std::vector<std::uint32_t> fields_;
    std::size_t field_programs_{};
    std::size_t field_noises_{};
    std::vector<ShaderGraphWarning> warnings_;
    // Each Bevel node's SG_OP_BEVEL result register (warn_bevel_in_displacement).
    std::vector<std::pair<std::uint32_t, Uuid>> bevels_;
    std::uint32_t next_reg_{0};
};

}  // namespace vecto::core::shader_lowering
