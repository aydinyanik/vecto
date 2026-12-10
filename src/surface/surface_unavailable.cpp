// Point Cloud > Mesh without the Poisson SDK lane (tools/setup_poisson.py): the command stays
// visibly unavailable instead of failing to build.
#include "vecto/core/surface_reconstruction.hpp"

#include <stdexcept>

namespace vecto::core {

bool surface_reconstruction_available() noexcept { return false; }

SurfaceMesh reconstruct_surface(std::span<const SurfaceSample>, const SurfaceReconstructionSettings&, std::stop_token,
    const std::function<void(float)>&) {
  throw std::runtime_error("Meshing is unavailable in this build");
}

}  // namespace vecto::core
