#pragma once

// Host-side construction of the shader interpreters' rendering camera (shader_camera.hpp) from
// a core::CameraView, shared by the path tracer (make_ray_camera) and the particle kernels.

#include "vecto/core/shader_camera.hpp"
#include "vecto/core/spatial.hpp"

#include <cmath>

namespace vecto::core::shader {

// The camera of `view` for World points whose artboard position is `artboard_from_world` of
// them (identity when World is the document space itself). Camera is the view space scaled
// to document pixels; Window is the ideal (undistorted) projection over the view's frame.
[[nodiscard]] inline ShaderCamera shader_camera(const CameraView& view, const SpatialMatrix& artboard_from_world) {
    ShaderCamera result;
    const auto intrinsics = camera_intrinsics(view);
    if (!(view.width > 0) || !(view.height > 0) || !std::isfinite(intrinsics.fx) || !std::isfinite(intrinsics.fy)) {
        return result;
    }
    // View units per artboard pixel: the scale of the view transform.
    const auto& v = view.world_to_view.m;
    const double determinant = v[0] * (v[5] * v[10] - v[6] * v[9]) - v[1] * (v[4] * v[10] - v[6] * v[8]) +
                               v[2] * (v[4] * v[9] - v[5] * v[8]);
    const double per_pixel = std::cbrt(std::abs(determinant));
    if (!(per_pixel > 0) || !std::isfinite(per_pixel)) {
        return result;
    }
    const auto view_from_world = compose(view.world_to_view, artboard_from_world);
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned column = 0; column < 4; ++column) {
            result.camera_from_world[row * 4 + column] = float(view_from_world.m[row * 4 + column] / per_pixel);
        }
    }
    // An orthographic view maps view units, not ratios: scale back from Camera pixels.
    const double units = intrinsics.orthographic ? per_pixel : 1.0;
    result.projection[0] = float(intrinsics.fx * units / view.width);
    result.projection[1] = float(intrinsics.fy * units / view.height);
    result.projection[2] = float(intrinsics.cx / view.width);
    result.projection[3] = float(intrinsics.cy / view.height);
    result.mode = intrinsics.orthographic ? 2.0f : 1.0f;
    return result;
}

}  // namespace vecto::core::shader
