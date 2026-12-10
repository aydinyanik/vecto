// Shader program emission (docs/features/shader-graph.md 6.8 steps 5-6): per-segment dead
// code removal, register allocation by value lifetime, words and hashes.

#include "shader_graph_compiler.hpp"

#include <algorithm>
#include <unordered_map>

namespace vecto::core::shader_compile {
namespace {

constexpr std::uint32_t kUnused = ~0u;
// Program size limit (6.7).
constexpr std::size_t kMaximumProgramBytes = 64u * 1024u;

std::uint64_t fnv(std::uint64_t hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

// RAMP, CURVE, SCALAR_NOISE and INPUT use the d field as a count, not a register.
bool reads_d(std::uint32_t op) {
    return op != SG_OP_RAMP && op != SG_OP_CURVE && op != SG_OP_SCALAR_NOISE && op != SG_OP_INPUT;
}

struct Allocated final {
    std::vector<std::uint32_t> words;
    std::uint32_t registers{};
    std::uint32_t inputs{};
    std::array<std::uint32_t, SG_OUTPUT_COUNT> outputs{};
};

std::string allocate(const std::vector<Instruction>& code, const Segment& segment, Allocated& result) {
    // Liveness: walk back from the outputs.
    std::vector<bool> live_value(code.size() + 1, false);
    std::unordered_map<std::uint32_t, std::size_t> defined_at;
    for (std::size_t i = 0; i < code.size(); ++i) {
        defined_at[code[i].dst] = i;
    }
    std::vector<bool> keep(code.size(), false);
    std::vector<std::uint32_t> pending;
    for (const auto reg : segment.outputs) {
        if (reg != kUnused) {
            pending.push_back(reg);
        }
    }
    while (!pending.empty()) {
        const auto reg = pending.back();
        pending.pop_back();
        const auto at = defined_at.find(reg);
        if (at == defined_at.end() || keep[at->second]) {
            continue;
        }
        keep[at->second] = true;
        const auto& instruction = code[at->second];
        for (std::size_t k = 0; k < 4; ++k) {
            if (instruction.operand[k] != kUnused && (k != 3 || reads_d(instruction.op))) {
                pending.push_back(instruction.operand[k]);
            }
        }
    }
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (keep[i]) {
            order.push_back(i);
        }
    }
    if (order.size() > SG_MAX_INSTRUCTIONS) {
        return "The graph needs " + std::to_string(order.size()) + " instructions; the limit is " +
               std::to_string(SG_MAX_INSTRUCTIONS) + ".";
    }
    // Last use of every virtual register (outputs stay live to the end).
    std::unordered_map<std::uint32_t, std::size_t> last_use;
    for (std::size_t step = 0; step < order.size(); ++step) {
        const auto& instruction = code[order[step]];
        for (std::size_t k = 0; k < 4; ++k) {
            if (instruction.operand[k] != kUnused && (k != 3 || reads_d(instruction.op))) {
                last_use[instruction.operand[k]] = step;
            }
        }
    }
    for (const auto reg : segment.outputs) {
        if (reg != kUnused) {
            last_use[reg] = order.size();
        }
    }
    std::unordered_map<std::uint32_t, std::uint32_t> physical;
    std::vector<bool> busy(SG_MAX_REGISTERS, false);
    std::uint32_t high = 0;
    for (std::size_t step = 0; step < order.size(); ++step) {
        const auto& instruction = code[order[step]];
        std::array<std::uint32_t, 4> source{};
        for (std::size_t k = 0; k < 4; ++k) {
            const auto reg = instruction.operand[k];
            if (k == 3 && !reads_d(instruction.op)) {
                source[k] = instruction.count;
            } else {
                source[k] = reg == kUnused ? 0u : physical.at(reg);
            }
        }
        // Operands whose last use is this instruction free their register before the
        // destination is chosen, so `dst` may reuse one of them.
        for (std::size_t k = 0; k < 4; ++k) {
            const auto reg = instruction.operand[k];
            if (reg != kUnused && (k != 3 || reads_d(instruction.op)) && last_use[reg] == step) {
                busy[physical.at(reg)] = false;
            }
        }
        const auto free = std::ranges::find(busy, false);
        if (free == busy.end()) {
            return "The graph needs more than " + std::to_string(SG_MAX_REGISTERS) +
                   " values at once; simplify it or split the work.";
        }
        const auto dst = std::uint32_t(free - busy.begin());
        busy[dst] = last_use.contains(instruction.dst);
        physical[instruction.dst] = dst;
        high = std::max(high, dst + 1);
        if (instruction.op == SG_OP_INPUT) {
            result.inputs |= 1u << instruction.imm;
            // Clone Info's and Wireframe's count is their channel, never a Bump offset point.
            if (instruction.count != 0u && instruction.imm != SG_INPUT_CLONE && instruction.imm != SG_INPUT_WIREFRAME) {
                // An input at a Bump offset point (Texture Coordinate) moves by the offsets.
                result.inputs |= 1u << SG_INPUT_BUMP_DX_WORLD | 1u << SG_INPUT_BUMP_DY_WORLD |
                                 1u << SG_INPUT_BUMP_DX_OBJECT | 1u << SG_INPUT_BUMP_DY_OBJECT;
            }
        }
        result.words.push_back(instruction.op | dst << 8u | source[0] << 16u | source[1] << 24u);
        result.words.push_back(source[2] | source[3] << 8u | (instruction.imm & 0xffffu) << 16u);
    }
    for (std::size_t output = 0; output < SG_OUTPUT_COUNT; ++output) {
        const auto reg = segment.outputs[output];
        result.outputs[output] = reg == kUnused ? SG_OUTPUT_NONE : physical.at(reg);
    }
    result.registers = high;
    return {};
}

}  // namespace

std::string emit_program(const std::vector<Instruction>& code, const std::array<Segment, SG_SEGMENT_COUNT>& segments,
                         std::vector<float> pool, ShaderProgram& program, std::span<const std::uint32_t> fields) {
    if (pool.size() > SG_MAX_POOL_ROWS * 4u) {
        return "The graph needs " + std::to_string(pool.size() / 4u) + " values; the limit is " +
               std::to_string(SG_MAX_POOL_ROWS) + ".";
    }
    std::array<Allocated, SG_SEGMENT_COUNT> allocated;
    for (std::size_t segment = 0; segment < SG_SEGMENT_COUNT; ++segment) {
        if (auto error = allocate(code, segments[segment], allocated[segment]); !error.empty()) {
            return error;
        }
    }
    auto& words = program.words;
    words.assign(SG_HEADER_WORDS + SG_SEGMENT_COUNT * SG_SEGMENT_WORDS, 0u);
    words[0] = SG_PROGRAM_MAGIC;
    words[1] = SG_PROGRAM_VERSION;
    words[2] = std::uint32_t(pool.size() / 4u);
    std::uint32_t inputs = 0;
    for (std::size_t segment = 0; segment < SG_SEGMENT_COUNT; ++segment) {
        const auto& part = allocated[segment];
        const auto record = SG_HEADER_WORDS + segment * SG_SEGMENT_WORDS;
        words[record + 0] = std::uint32_t(words.size());
        words[record + 1] = std::uint32_t(part.words.size() / SG_INSTRUCTION_WORDS);
        words[record + 2] = part.registers;
        words[record + 3] = part.inputs;
        for (std::size_t output = 0; output < SG_OUTPUT_COUNT; ++output) {
            words[record + 4 + output] = part.outputs[output];
        }
        words.insert(words.end(), part.words.begin(), part.words.end());
        inputs |= part.inputs;
    }
    words[3] = inputs;
    words[8] = std::uint32_t(program.textures.size());
    // The fields part (6.6): SG_OP_FIELD names a program by its word in this part.
    words[9] = std::uint32_t(words.size());
    const auto instructions = words.size();
    words.insert(words.end(), fields.begin(), fields.end());
    if (words.size() * sizeof(std::uint32_t) > kMaximumProgramBytes) {
        return "The graph's program needs " + std::to_string(words.size() * sizeof(std::uint32_t) / 1024u) +
               " KiB; the limit is " + std::to_string(kMaximumProgramBytes / 1024u) + " KiB.";
    }
    program.inputs_mask = inputs;
    program.pool = std::move(pool);
    // Structure: every word before the fields part except the hash words themselves, the
    // fields part's size and the texture table (6.9). Values: the pool and the Field programs,
    // whose placements move with animation.
    auto structure = fnv(14695981039346656037ull, words.data(), instructions * sizeof(std::uint32_t));
    const auto field_words = std::uint64_t(fields.size());
    structure = fnv(structure, &field_words, sizeof(field_words));
    for (const auto& slot : program.textures) {
        const auto& source = slot.source;
        const std::array<std::uint8_t, 4> flags{std::uint8_t(source.kind), std::uint8_t(slot.color), slot.wrap_u,
                                                slot.wrap_v};
        const std::array<double, 4> bounds{source.bounds.x, source.bounds.y, source.bounds.width, source.bounds.height};
        structure = fnv(structure, flags.data(), flags.size());
        structure = fnv(structure, source.target.text().data(), source.target.text().size() + 1);
        structure = fnv(structure, source.channel.data(), source.channel.size() + 1);
        structure = fnv(structure, bounds.data(), sizeof(bounds));
    }
    program.structure_hash = structure;
    program.values_hash = fnv(14695981039346656037ull, program.pool.data(), program.pool.size() * sizeof(float));
    program.values_hash = fnv(program.values_hash, fields.data(), fields.size() * sizeof(std::uint32_t));
    words[4] = std::uint32_t(program.structure_hash);
    words[5] = std::uint32_t(program.structure_hash >> 32u);
    words[6] = std::uint32_t(program.values_hash);
    words[7] = std::uint32_t(program.values_hash >> 32u);
    return {};
}

}  // namespace vecto::core::shader_compile
