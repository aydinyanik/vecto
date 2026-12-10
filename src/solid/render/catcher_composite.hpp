#pragma once
#include "display.hpp"
#include <glm/glm.hpp>

namespace vecto::solid {
#if defined(__CUDACC__)
#define SOLID_CATCHER_FN __device__ inline
#else
#define SOLID_CATCHER_FN inline
#endif
// The traced layer of a catcher film. The canvas draws all artwork C; the layer L is
// composited over it by srcOver (L + (1 - L.a) C). Along a receiver sample the canvas
// shows front artwork F, artwork behind the receiver X and transparency Y
// (ReceiverLighting, scene.hpp). With a per-channel shadow s (the relative shadowing
// of the receiver: baseline vs. with objects, so environment brightness never crushes
// a half shadow), sigma = max(s) and the added light A objects bring to it:
//   Shadows on Transparent Areas on:  L = (sigma (F + X + Y) - s (X + Y) + A, sigma)
//     -> F + (1 - s) X + Y ((sigma - s) + (1 - sigma) K) + A, K being what the canvas
//        shows through transparency: front artwork is kept exactly, artwork behind is
//        darkened per channel and transparency gets a shadow layer of alpha sigma
//        tinted (sigma - s) (a coloured shadow, exact over white).
//   off:                              L = (-s X + A, 0)
//     -> C - s X: only artwork behind the catcher darkens; no alpha is added anywhere.
// A visible solid replaces the canvas (its foreground has alpha 1). F and X come from
// the traced artwork planes, so they match the canvas up to texture resolution.
// `receiver`, `baseline`, `lit` and `foreground` are per-sample averages in the
// rendering space; the result is the working-space (Rec.709) display pixel.
SOLID_CATCHER_FN DisplayPixel catcher_display(Pixel foreground,const ReceiverLighting& receiver,Vec3 baseline,
    Vec3 lit,color::RgbMatrix to_rec709) {
  const auto* m=to_rec709.m;
  const auto convert=[m](float r,float g,float b) {
    return glm::vec3(m[0]*r+m[1]*g+m[2]*b,m[3]*r+m[4]*g+m[5]*b,m[6]*r+m[7]*g+m[8]*b);
  };
  const auto unshadowed=glm::max(convert(baseline.x,baseline.y,baseline.z),glm::vec3(0));
  const auto shadowed=glm::max(convert(lit.x,lit.y,lit.z),glm::vec3(0));
  glm::vec3 shadow(0);
  for (int c=0;c<3;++c)
    if (unshadowed[c]>1e-8f) shadow[c]=glm::clamp((unshadowed[c]-shadowed[c])/unshadowed[c],0.f,1.f);
  const float sigma=glm::max(shadow.x,glm::max(shadow.y,shadow.z));
  const auto added=glm::max(shadowed-unshadowed,glm::vec3(0));
  const auto rgb=convert(foreground.r,foreground.g,foreground.b)+
      sigma*convert(receiver.canvas.x,receiver.canvas.y,receiver.canvas.z)-
      shadow*convert(receiver.shaded.x,receiver.shaded.y,receiver.shaded.z)+added;
  const float alpha=glm::clamp(foreground.a+sigma*receiver.alpha,0.f,1.f);
  return {half_bits(rgb.r),half_bits(rgb.g),half_bits(rgb.b),half_bits(alpha)};
}
// A film sum of `samples` catcher samples as per-sample averages.
SOLID_CATCHER_FN ReceiverLighting average_receiver(const ReceiverLighting& sum,unsigned samples) {
  const float scale=samples ? 1.f/float(samples) : 0.f;
  const auto times=[scale](Vec3 value) { return Vec3{value.x*scale,value.y*scale,value.z*scale}; };
  return {times(sum.baseline),times(sum.with_objects),times(sum.canvas),times(sum.shaded),sum.weight*scale,
          sum.alpha*scale};
}
SOLID_CATCHER_FN Pixel average_pixel(Pixel sum,unsigned samples) {
  const float scale=samples ? 1.f/float(samples) : 0.f;
  return {sum.r*scale,sum.g*scale,sum.b*scale,sum.a*scale};
}
// The display pixel of a film sum (no denoising).
SOLID_CATCHER_FN DisplayPixel catcher_display(Pixel sum,const ReceiverLighting& receiver,unsigned samples,
    color::RgbMatrix to_rec709) {
  const auto average=average_receiver(receiver,samples);
  return catcher_display(average_pixel(sum,samples),average,average.baseline,average.with_objects,to_rec709);
}
}  // namespace vecto::solid
#undef SOLID_CATCHER_FN
