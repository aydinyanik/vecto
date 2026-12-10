#pragma once
// Surface reconstruction from oriented points (Point Cloud > Mesh; gaussian-splats.md section 12):
// screened Poisson reconstruction, the method compositing packages bake a dense cloud to a mesh
// with. The points and the mesh share one space; nothing here knows documents or files.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <stop_token>
#include <vector>

namespace vecto::core {

struct SurfaceSample final {
  std::array<float, 3> position{};
  std::array<float, 3> normal{};   // unit, pointing out of the surface (towards where it was seen from)
  std::array<float, 3> color{};    // 0-1; carried to the mesh as it is
  float spacing{};                 // the distance to the neighbouring samples on the surface
};

// Indexed triangles with a position, a unit normal and a colour per vertex.
struct SurfaceMesh final {
  std::vector<float> positions;         // three per vertex
  std::vector<float> normals;           // three per vertex
  std::vector<float> colors;            // three per vertex, 0-1
  std::vector<std::uint32_t> triangles; // three vertex indices per triangle
  unsigned depth{};                     // the octree depth it was solved at

  [[nodiscard]] std::size_t vertex_count() const noexcept { return positions.size() / 3; }
  [[nodiscard]] std::size_t triangle_count() const noexcept { return triangles.size() / 3; }
};

struct SurfaceReconstructionSettings final {
  // The mesh stays within both (the glTF importer's limits): a finer solve that would exceed
  // them is solved one level coarser instead.
  std::size_t max_triangles{900'000};
  std::size_t max_vertices{900'000};
  // A reconstructed vertex is kept while a sample lies within one to two times this many of that
  // sample's spacings; the closed surface Poisson reconstruction draws across unmeasured space is
  // dropped. A larger value closes wider gaps and leaves a wider rim around the samples.
  float support{2};
};

// Whether this build carries the solver (the Poisson SDK lane, tools/setup_poisson.py).
[[nodiscard]] bool surface_reconstruction_available() noexcept;

// Thrown by reconstruct_surface when `stop` was requested.
struct SurfaceReconstructionStopped final {};

// Reconstructs the surface the samples lie on. `progress` receives a fraction in [0, 1] from the
// calling thread. Throws std::runtime_error with a message for the user when the samples are too
// few, the solver fails or the build has no solver, and SurfaceReconstructionStopped on a stop
// (checked between the solver's stages; a running stage finishes first). One reconstruction runs
// at a time; a second caller waits.
[[nodiscard]] SurfaceMesh reconstruct_surface(std::span<const SurfaceSample> samples,
    const SurfaceReconstructionSettings& settings, std::stop_token stop = {},
    const std::function<void(float)>& progress = {});

}  // namespace vecto::core
