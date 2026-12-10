// Texture Coordinate (docs/features/shader-graph.md 5.3): Blender's node, one output socket per
// coordinate; each wired output lowers on its own (Compiler::lower).

#include "shader_graph_compiler_internal.hpp"

namespace vecto::core::shader_lowering {

// Every output is in Vecto's spaces (5.2): document pixels, X right, Y down, Z away from the
// viewer. Generated, Camera and Window are built-in inputs the renderers derive per point
// (SG_INPUT_GENERATED / CAMERA / WINDOW); inside a Bump node's offset copies op() marks them
// with the offset point, so the relief follows them as it follows Position and UV.
Value Compiler::lower_texture_coordinate(const PropertyGraphNode& node) {
    const auto output = output_;
    const auto input_op = [&](std::uint32_t which, Type type) {
        return op(SG_OP_INPUT, type, {}, which);
    };
    if (output == "normal") {
        // Blender's Normal output: the Object-space normal.
        return input_op(SG_INPUT_NORMAL_OBJECT, Type::vec3);
    }
    if (output == "uv") {
        const bool second = choice(node, "shader.uv_set") == "uv1";
        return input_op(second ? SG_INPUT_UV1 : SG_INPUT_UV0, Type::vec2);
    }
    if (output == "object") {
        // Object space in document pixels (Blender: object units).
        return input_op(SG_INPUT_POSITION_OBJECT, Type::vec3);
    }
    if (output == "camera") {
        return input_op(SG_INPUT_CAMERA, Type::vec3);
    }
    if (output == "window") {
        return input_op(SG_INPUT_WINDOW, Type::vec3);
    }
    if (output == "reflection") {
        // The view direction mirrored about the shading normal, in World (Cycles:
        // 2 dot(N, I) N - I, with I toward the viewer).
        const auto toward_viewer = input_op(SG_INPUT_VIEW_DIRECTION, Type::vec3);
        const auto normal = input_op(SG_INPUT_NORMAL, Type::vec3);
        const auto incoming = op(SG_OP_NEGATE, Type::vec3, {toward_viewer});
        return op(SG_OP_REFLECT, Type::vec3, {incoming, normal});
    }
    return input_op(SG_INPUT_GENERATED, Type::vec3);
}

}  // namespace vecto::core::shader_lowering
