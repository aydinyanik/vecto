#pragma once

// Camera Projection cameras at resolution (docs/features/shader-graph.md 5.5): the camera each
// Camera Projection node of a Material graph projects from, for one frame.

#include "shader_graph_compiler.hpp"

#include <memory>
#include <vector>

namespace vecto::core {

class Document;
struct CameraView;
struct NodeGraphTag;
struct Uuid;

// The projection rows of `view` (ShaderCameraInput): its frame as UV 0..1 with the origin top
// left, as the cards and the path tracer frame it (camera_intrinsics). Lens distortion is not
// applied. `node` and `warning` are left empty.
[[nodiscard]] ShaderCameraInput shader_camera_projection(const CameraView& view);

// The camera of each Camera Projection node in `material`'s graph (a compile context's
// `cameras`), from `document` as sampled at the frame. An empty reference reads the output
// camera of `owner`'s artboard (the implicit front view when it has none); `owner` empty (the
// 3D Preview) leaves such nodes without a camera. Null when the graph has no such node.
[[nodiscard]] std::shared_ptr<const std::vector<ShaderCameraInput>> shader_camera_inputs(
    const Document&, const Uuid& material, const NodeGraphTag&, const Uuid& owner);

}  // namespace vecto::core
