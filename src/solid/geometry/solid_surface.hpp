#pragma once
#include "solid/geometry/solid_mesh.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/solid_intent.hpp"
#include <array>

namespace vecto::solid {
// Disposable filled-domain basis, in artboard pixels with +Y up (the mesh maps
// back to +Y down). Amount and Direction changes reuse its triangulation, inward
// distances and zero-boundary Poisson solution.
struct SurfaceBasis {
  std::vector<core::Point> points;
  std::vector<Triangle> triangles;
  std::vector<std::array<std::uint32_t,2>> rim;
  std::vector<bool> boundary;
  std::vector<double> distance, puff;
  // Derived profile refinement only; the cached solve keeps this empty.
  std::vector<core::Point> profile_gradient;
  double refinement_ms{}, solve_ms{};
  double sampling_ms{}, triangulation_ms{};
};
SurfaceBasis make_surface_basis(const core::CanonicalPath&, double tolerance);
Mesh make_surface(const SurfaceBasis&, const core::SolidIntent&, double* normals_ms=nullptr);
} // namespace vecto::solid
