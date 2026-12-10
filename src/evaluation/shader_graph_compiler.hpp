#pragma once

// compile_shader_graph (docs/features/shader-graph.md 6.8): a Material graph to a
// backend-neutral shader program. Runs in the evaluator, never in a renderer.

#include "vecto/core/shader_program.hpp"
#include "vecto/core/surface_material.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

struct NodeGraphTag;

// A Noise source of a Sample Field program: the shader_noise_volume.hpp record whose first pool
// row the compiler writes into `word` (float 11 of the record holds the Evolution).
struct ShaderFieldNoise final {
    std::uint32_t word{};
    std::vector<float> record;
    friend bool operator==(const ShaderFieldNoise&, const ShaderFieldNoise&) = default;
};

// The Field stack a Sample Field node reads this frame (6.6), compiled from the document by
// shader_field_inputs (shader_graph_resolve.hpp). Empty words read 0; `warning` shows on the
// node (an unsupported Field kind, a missing Field).
struct ShaderFieldInput final {
    Uuid node;
    std::vector<std::uint32_t> words;
    std::vector<ShaderFieldNoise> noises;
    std::string warning;
    friend bool operator==(const ShaderFieldInput&, const ShaderFieldInput&) = default;
};

// The camera a Camera Projection node projects from this frame (5.5), resolved from the document
// by shader_camera_inputs (shader_camera_inputs.hpp). For a World point p (document space) in
// homogeneous form (p, 1): U = dot(u_row, p) / dot(w_row, p) and V likewise over the camera's
// frame (0..1, origin top left); depth = dot(depth_row, p) is the view depth (positive in front).
// `eye` is (position, 1) for a perspective camera and (towards the camera, 0) for an
// orthographic one. `footprint` is d(UV)/d(document unit) at w = 1, for texture filtering.
struct ShaderCameraInput final {
    Uuid node;
    std::array<float, 4> u_row{};
    std::array<float, 4> v_row{};
    std::array<float, 4> w_row{0, 0, 0, 1};
    std::array<float, 4> depth_row{0, 0, 0, 1};
    std::array<float, 4> eye{0, 0, -1, 0};
    float footprint{};
    // False when the node has no camera (missing, invalid): it then reads UV 0 and 0.
    bool valid{};
    std::string warning;
    friend bool operator==(const ShaderCameraInput&, const ShaderCameraInput&) = default;
};
struct ShaderCompileContext final {
    double frame{};
    double seconds{};
    // The timeline's frames per second; Image Texture Time timing reads it (0: one per second).
    double fps{};
    // Sample Field programs by node. Without them (a compile with no document) every Sample
    // Field reads 0 quietly.
    std::shared_ptr<const std::vector<ShaderFieldInput>> fields{};
    // Camera Projection cameras by node. Without them (a compile with no document) a Camera
    // Projection reads UV 0 and Inside/Facing 0.
    std::shared_ptr<const std::vector<ShaderCameraInput>> cameras{};
    // A program for flat particles (SG-005): Particle Info reads the particle and the Surface
    // Output's Base Color, Emission and Opacity go to the particle segment (and Opacity to the
    // opacity segment, for the particle shadow pass). Otherwise Particle Info compiles to its
    // stated defaults.
    bool particles{};
    // A surface program for Object-particle copies (SG-006): Particle Info reads the copy's particle
    // (its centre as Position) in the ordinary surface and opacity segments; elsewhere it reads 0.
    bool particle_surface{};
};

// What a Material graph renders. `surface` holds the Surface Output's values that are the same
// at every point (folded constants) and its settings; `program` is set only when some output
// varies per point, so a graph without wiring costs exactly what a fixed-slot Material does.
// A problem that does not disable the graph, shown on the node's card (8.1).
struct ShaderGraphWarning final {
    Uuid node;
    std::string text;
    friend bool operator==(const ShaderGraphWarning&, const ShaderGraphWarning&) = default;
};

struct ShaderGraphResult final {
    SurfaceValues surface;
    ShaderProgramRef program;
    std::string diagnostic;
    Uuid node;
    float subsurface_radius{10.0f};
    std::vector<ShaderGraphWarning> warnings;
};

[[nodiscard]] ShaderGraphResult compile_shader_graph(const NodeGraphTag&, const ShaderCompileContext&);

namespace shader_compile {

// One SSA instruction of the compiler (virtual registers; ~0u = unused operand).
struct Instruction final {
    std::uint32_t op{};
    std::uint32_t dst{};
    std::array<std::uint32_t, 4> operand{~0u, ~0u, ~0u, ~0u};
    std::uint32_t imm{};
    std::uint32_t count{};
};

// A segment before allocation: the SSA list and the virtual register of each output
// (~0u when the output is not written).
struct Segment final {
    std::array<std::uint32_t, SG_OUTPUT_COUNT> outputs{};
};

// Removes dead instructions per segment, allocates physical registers, emits the words and
// hashes. `fields` is the fields part (the Field programs SG_OP_FIELD reads). Returns an error
// text on a limit, empty on success.
[[nodiscard]] std::string emit_program(const std::vector<Instruction>& code,
                                       const std::array<Segment, SG_SEGMENT_COUNT>& segments,
                                       std::vector<float> pool, ShaderProgram& program,
                                       std::span<const std::uint32_t> fields = {});

}  // namespace shader_compile

}  // namespace vecto::core
