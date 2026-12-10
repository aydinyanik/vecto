#pragma once

// The rendering camera as the shader interpreters read it for Texture Coordinate's Camera and
// Window outputs (docs/features/shader-graph.md 5.3; SG_INPUT_CAMERA, SG_INPUT_WINDOW). Plain
// data, device-compatible: the path tracer keeps one in its RayCamera, the Filament viewport
// passes it as material parameters and the particle kernels in their material records.
// shader_camera_view.hpp builds it from a core::CameraView on the host.

namespace vecto::core::shader {

struct ShaderCamera {
    // Row-major 3x4: Camera = camera_from_world x (World, 1). World is document space (5.2,
    // pixels, Y down, Z away); Camera is the camera's view space in document pixels: X right,
    // Y down, Z forward.
    float camera_from_world[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    // Window of a Camera point (X, Y, Z): (projection[0] X / Z + projection[2],
    // projection[1] Y / Z + projection[3]); orthographic, without the division by Z. 0..1
    // across the camera's frame, X right, Y down.
    float projection[4] = {0, 0, 0.5f, 0.5f};
    // 1: perspective, 2: orthographic; 0: no camera renders the point (Camera, Window read zero).
    float mode = 0;
};

}  // namespace vecto::core::shader
