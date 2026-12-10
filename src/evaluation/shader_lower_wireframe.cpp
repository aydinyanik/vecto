// Wireframe lowering of compile_shader_graph (docs/features/shader-graph.md 5.3): the shaded
// triangles' edges as a Fac mask and a Color, like Redshift's Wireframe node. The renderers
// supply the distances to the edges (SG_INPUT_WIREFRAME); everything else is ordinary
// instructions, so Wire Color, Background and Thickness may vary per point at no extra cost.

#include "shader_graph_compiler_internal.hpp"

namespace vecto::core::shader_lowering {

namespace {

Value number(float value) {
    return constant_value(Type::number, value);
}

}  // namespace

Value Compiler::lower_wireframe(const PropertyGraphNode& node) {
    const auto n = Type::number;
    // The Color and Fac outputs share one mask.
    const auto fac = shared(node, [&] {
        const auto* hide = graph_shader_value(node, kShaderWireframeHideInternal);
        const auto* flag = hide ? std::get_if<bool>(hide) : nullptr;
        const auto channel = flag && *flag ? SG_WIREFRAME_POLYGON : SG_WIREFRAME_ALL;
        const auto wire = op(SG_OP_INPUT, Type::color, {}, SG_INPUT_WIREFRAME, channel);
        const auto lane = [&](std::uint32_t component) {
            return op(SG_OP_SWIZZLE, n, {wire}, lanes(component, component, component, component));
        };
        // Thickness is the line's full width; each triangle draws the half on its side.
        const auto thickness = op(SG_OP_MAX, n, {property(node, kShaderWireframeThickness, n), number(0)});
        const auto half = op(SG_OP_MULTIPLY, n, {thickness, number(0.5f)});
        // A one-pixel ramp at the line's border antialiases it; a point without a known pixel
        // size (z 0) gets a hard border.
        Value coverage;
        if (choice(node, kShaderWireframeUnits) == "document") {
            const auto pixel = op(SG_OP_MAX, n, {lane(2u), number(1.0e-6f)});
            coverage = op(SG_OP_DIVIDE, n, {op(SG_OP_SUBTRACT, n, {half, lane(0u)}), pixel});
        } else {
            coverage = op(SG_OP_SUBTRACT, n, {half, lane(1u)});
        }
        coverage = op(SG_OP_CLAMP, n, {op(SG_OP_ADD, n, {coverage, number(0.5f)}), number(0), number(1)});
        // w is 0 where the renderer has no edges for the point: no wire there.
        return op(SG_OP_MULTIPLY, n, {coverage, lane(3u)});
    });
    if (output_ == "fac") {
        return fac;
    }
    const auto wire = property(node, kShaderWireframeColor, Type::color);
    const auto background = property(node, kShaderWireframeBackground, Type::color);
    return op(SG_OP_LERP, Type::color, {background, wire, fac});
}

}  // namespace vecto::core::shader_lowering
