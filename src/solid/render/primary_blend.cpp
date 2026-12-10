#include "primary_blend.hpp"
#include "primary_blend_device.hpp"
namespace vecto::solid {
Pixel primary_blend(Pixel source, Pixel destination, core::BlendMode mode, core::BlendModeSpace space) noexcept {
  return blend_primary_pixel(source,destination,mode,space);
}
}
