#pragma once
#include <cmath>
// Device-shared parameters of the presenter-artwork kernels (shading_kernel.cu): the
// imported RGBA16F image becomes a CanvasTexture level chain in the rendering space.
namespace vecto::solid {
struct Pixel;
// Shared CPU/CUDA reference: unassociate before transfer and before mip filtering.
#if defined(__CUDACC__)
__host__ __device__
#endif
inline float artwork_slot_channel(float associated,float alpha,unsigned mode) {
  if (!(alpha>0)) return 0;
  const float linear=associated/alpha;
  return mode==2 ? (linear<=.0031308f ? 12.92f*linear : 1.055f*powf(linear,1.f/2.4f)-.055f) : linear;
}

// Level 0 from a half-float RGBA texture object (untagged linear Rec.709,
// premultiplied). Colour channels clamp to [0, alpha]: reflectance is physical.
struct ArtworkConversion {
  unsigned long long source{}; // CUtexObject, unnormalized coordinates, point sampled
  Pixel* target{};
  unsigned width{}, height{};
  float to_rendering[9]{};     // Row-major Rec.709 -> rendering space
  bool signed_prefix{};
  bool raw_data{};
  unsigned mode{};
};
// The next mip level as a 2x2 box of `source` (CanvasTexture's contiguous layout).
struct ArtworkLevel {
  const Pixel* source{};
  Pixel* target{};
  unsigned width{}, height{};  // Extent of `source`
};
}
