#pragma once
#include "coverage_lattice.hpp"
#include "vecto/core/puppet_mesh_data.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {

// Building a Puppet mesh from artwork (puppet_mesh_build.cpp). The mesh itself and its
// queries are shared with the game runtime (runtime/solver, vecto/core/puppet_mesh_data.hpp);
// building it needs the coverage lattice and the triangulation and stays in Vecto.
struct PuppetMeshOptions final {
  std::uint32_t triangles{600};
  double expansion{4};
};

// The artwork's coverage on a lattice: what the mesh is built from, hashed so equal
// coverage (a re-decoded video frame, an unchanged edit) reuses one mesh.
struct PuppetCoverage final {
  CoverageLattice lattice;
  std::vector<std::uint8_t> covered;
  std::uint64_t fingerprint{};
};
[[nodiscard]] std::optional<PuppetCoverage> puppet_coverage(const CoverageSource& source, double expansion);
// Sets the fingerprint from the lattice and the covered nodes.
void fingerprint_puppet_coverage(PuppetCoverage& coverage) noexcept;
// The disposable rest mesh of a Puppet's artwork in the Puppet's space: a constrained
// Delaunay triangulation of the coverage grown by the expansion, its outline following
// the artwork and its interior near-equilateral at the spacing the triangle count gives.
// Disconnected islands become separate components.
[[nodiscard]] std::shared_ptr<const PuppetMesh> build_puppet_mesh(const PuppetCoverage& coverage,
                                                                  const PuppetMeshOptions& options,
                                                                  std::string& problem, std::stop_token stop = {});
}  // namespace vecto::core
