#pragma once
// A reconstructed surface as a binary glTF file (Point Cloud > Mesh; gaussian-splats.md section
// 12): one mesh of indexed triangles with a position, a normal and a colour per vertex and an
// unlit, double-sided material, so it draws the measured colours as they are.
#include "vecto/core/surface_reconstruction.hpp"

#include <filesystem>

namespace vecto::core {

// Writes `mesh` into `folder` as `mesh-<digest>.glb` (equal meshes share one file) and returns
// the file. The mesh is in a Gaussian Splat's object space (native pixels, Y down, +Z forward);
// the file holds it in glTF's metres, Y up and -Z forward, so a glTF reference placed with the
// splat object's own transform lies exactly on the splats. `srgb` says the vertex colours are
// sRGB-encoded; glTF stores them linear. Throws std::runtime_error when the file cannot be written.
[[nodiscard]] std::filesystem::path write_surface_glb(const std::filesystem::path& folder, const SurfaceMesh& mesh, bool srgb);

}  // namespace vecto::core
