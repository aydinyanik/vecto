#include "../gpu_image_cost.hpp"
namespace vecto::renderer {
// Direct3D 12 placement and rounding have not been measured; keep the estimate.
std::uint64_t gpu_image_cost(GrDirectContext*, const SkImage& image) {
  return estimated_gpu_image_cost(image);
}
}  // namespace vecto::renderer
