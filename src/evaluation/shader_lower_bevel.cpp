// Bevel lowering of compile_shader_graph (docs/features/shader-graph.md 5.4): Blender's Bevel
// node, rounded-edge normals traced by the path tracer (SG_OP_BEVEL, shader_bevel.hpp).

#include "shader_graph_compiler_internal.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core::shader_lowering {

Value Compiler::lower_bevel(const PropertyGraphNode& node) {
    // The shading normal is both the unwired Normal and the reference the bevel turns
    // (SG_OP_BEVEL's c operand), so the segment always reads SG_INPUT_NORMAL.
    const auto shading = op(SG_OP_INPUT, Type::vec3, {}, SG_INPUT_NORMAL);
    const auto normal = input(node, 0, Type::vec3, shading);
    const auto radius = property(node, kShaderBevelRadius, Type::number);
    const auto samples = std::clamp<std::int64_t>(integer_setting(node, kShaderBevelSamples),
                                                  shader::bevel::kMinSamples, shader::bevel::kMaxSamples);
    if (radius.constant && !(radius.c[0] > 0.0f)) {
        // Cycles returns the shading normal for a zero Radius: the Normal input, normalized.
        return op(SG_OP_NORMALIZE, Type::vec3, {normal});
    }
    const auto result = op(SG_OP_BEVEL, Type::vec3, {normal, radius, shading}, std::uint32_t(samples));
    bevels_.emplace_back(result.reg, node.id);
    return result;
}

// Displacement runs before rays can be traced (Cycles: "can't ray-trace from shaders like
// displacement"): there SG_OP_BEVEL returns its Normal input unchanged. Warn on each Bevel node
// the Displacement value depends on, so the flat result is never a silent substitute.
void Compiler::warn_bevel_in_displacement(std::uint32_t displacement_reg) {
    if (bevels_.empty()) {
        return;
    }
    std::unordered_set<std::uint32_t> needed{displacement_reg};
    for (auto at = code_.rbegin(); at != code_.rend(); ++at) {
        if (!needed.contains(at->dst)) {
            continue;
        }
        for (const auto operand : at->operand) {
            if (operand != kUnused) {
                needed.insert(operand);
            }
        }
    }
    for (const auto& [reg, id] : bevels_) {
        if (!needed.contains(reg)) {
            continue;
        }
        const auto warned = std::ranges::any_of(warnings_, [&](const ShaderGraphWarning& w) { return w.node == id; });
        if (!warned) {
            warnings_.push_back({id, "Displacement ignores Bevel: rounded edges are traced while shading, after "
                                     "displacement. Wire Bevel into Surface Output Normal instead."});
        }
    }
}

}  // namespace vecto::core::shader_lowering
