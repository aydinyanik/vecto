#pragma once

// A compiled Material graph (docs/features/shader-graph.md 6): one backend-neutral block of
// words that every interpreter reads the same way, and the pool rows sampled for one frame.
// Built by compile_shader_graph (src/evaluation/shader_graph_compiler.hpp); never saved.

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/graph_texture_source.hpp"
#include "vecto/core/shader_program_opcodes.hpp"
#include "vecto/core/shader_program_ref.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

// One texture slot (6.5): each distinct (source, interpretation, wrap) a graph reads. Wrap is
// 0 repeat, 1 clamp, 2 mirror, as GltfTextureBinding::wrap_u.
struct ShaderTextureSlot final {
    GraphTextureSource source;
    bool color{true};
    std::uint8_t wrap_u{};
    std::uint8_t wrap_v{};
    // Image Texture: the number of the file shown this frame (texture_sequence.hpp). Bound
    // per frame; not part of the program's structure.
    std::optional<std::int64_t> frame;
    friend bool operator==(const ShaderTextureSlot&, const ShaderTextureSlot&) = default;
};

struct ShaderProgram final {
    // Header, segment records and instructions (shader_program_opcodes.hpp layout).
    std::vector<std::uint32_t> words;
    // Four floats per row; rewritten in place when a parameter changes or animates.
    std::vector<float> pool;
    // Deterministic hashes over the emitted words (6.9).
    std::uint64_t structure_hash{};
    std::uint64_t values_hash{};
    // Bits (1 << SG_INPUT_*) of the built-in inputs any segment reads.
    std::uint32_t inputs_mask{};
    // The texture table; slot i is SG_OP_TEXTURE's slot i. Part of the structure hash.
    std::vector<ShaderTextureSlot> textures;
    // Frame-rate value of the Surface Output (it sizes a walk, not a point).
    float subsurface_radius{10.0f};
    // The SG_SEGMENT_DISPLACEMENT segment has instructions: meshes with this Material are
    // diced and displaced (SG-007). Set by the compiler from the words; never saved.
    bool displaces{};
};

// A compile result: a program, or a diagnostic naming the node at fault. The Material then
// shows its fallback look.
struct ShaderCompileResult final {
    std::shared_ptr<const ShaderProgram> program;
    std::string diagnostic;
    Uuid node;
};

// True when the program reads the shaded particle (SG-005/SG-006): a Particle Info input or a Field
// program (whose Random and Particle Property sources may read it).
[[nodiscard]] inline bool shader_program_reads_particles(const ShaderProgram& program) noexcept {
    constexpr std::uint32_t particle_inputs = (1u << SG_INPUT_PARTICLE_AGE) | (1u << SG_INPUT_PARTICLE_LIFE) |
        (1u << SG_INPUT_PARTICLE_VELOCITY) | (1u << SG_INPUT_PARTICLE_ID) | (1u << SG_INPUT_PARTICLE_RANDOM) |
        (1u << SG_INPUT_PARTICLE_POSITION);
    const bool fields = program.words.size() > 9u && program.words[9] < program.words.size();
    return (program.inputs_mask & particle_inputs) != 0u || fields;
}

}  // namespace vecto::core
