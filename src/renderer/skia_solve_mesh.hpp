#pragma once
// Shared GPU pieces of the camera solve's canvas overlays (TRACK-003 T3a-2 point cloud, TRACK-004 T4c
// residuals; motion-tracking.md 11.3, 11.5): the quad index buffer (one per GPU context, on the drawing
// thread) and the solved-camera uniforms every solve mesh program declares under the same names
// (rotation, centre, lens, optics_k, optics_p, optics, optics_projection, homography; skia_lens_optics.hpp
// for the lens values), so one frame's camera, lens and source -> device homography are written once per
// draw and the programs project on the GPU without per-point CPU work.
#include "tracking_overlay.hpp"
#include "vecto/core/color.hpp"
#include "include/core/SkMesh.h"
#include "include/core/SkRefCnt.h"
#include <array>
#include <cstddef>

class GrDirectContext;
namespace vecto::renderer::detail {
inline constexpr std::size_t kSolveMeshQuads = 16384; // 65536 uint16 vertices per indexed draw
// Six indices per quad of four vertices (0 1 2, 0 2 3), kSolveMeshQuads quads, on `direct`'s context.
[[nodiscard]] sk_sp<SkMesh::IndexBuffer> solve_quad_indices(GrDirectContext* direct);
void put_uniform(std::byte* data, const SkMeshSpecification&, const char* name, const float* values, std::size_t count);
// The displayed frame's solved camera, the solve's lens and the plate homography of `view`.
void put_solve_camera(std::byte* data, const SkMeshSpecification&, const PointCloudView& view);
// A premultiplied sRGB colour uniform.
[[nodiscard]] std::array<float, 4> premul_color(core::Color);
} // namespace vecto::renderer::detail
