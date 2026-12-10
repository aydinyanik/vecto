#pragma once
#include "include/core/SkImage.h"
#include <algorithm>
#include <cstdint>
class GrDirectContext;
namespace vecto::renderer {
// The ledger cost of a texture-backed image when the backend cannot report its
// allocation: its pixels at 8 bytes each (RGBA F16) or Skia's own texture size.
inline std::uint64_t estimated_gpu_image_cost(const SkImage& image) {
  const auto pixels = std::uint64_t(image.width()) * image.height() * 8;
  return std::max<std::uint64_t>(pixels, image.textureSize());
}
// The device memory a texture-backed image occupies, including the driver's
// padding and allocation rounding where the backend can tell (Vulkan); otherwise
// the estimate above. Implemented per platform.
std::uint64_t gpu_image_cost(GrDirectContext* context, const SkImage& image);
}  // namespace vecto::renderer
