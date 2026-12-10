#pragma once
#include "vecto/color/proof_transform.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include "include/effects/SkRuntimeEffect.h"
#include <memory>

class SkShader;
namespace vecto::renderer {
// GPU form of color::ProofLut (ICC-004): the same cube-root domain mapping and
// trilinear interpolation of explicit nearest texels, from a (N*N)xN F16 atlas
// (x = r + b*N, y = g). It maps premultiplied working pixels to premultiplied
// proofed working pixels (or the gamut-warning color) and feeds the monitor/sRGB
// presentation shader: the proof runs before the display transform, never after.
class SkiaProofTransform final {
 public:
  explicit SkiaProofTransform(color::ProofPresentation presentation);
  [[nodiscard]] sk_sp<SkShader> shader(sk_sp<SkShader> input) const;
  [[nodiscard]] const color::ProofPresentation& presentation() const noexcept { return presentation_; }
 private:
  color::ProofPresentation presentation_;
  sk_sp<SkRuntimeEffect> effect_;
  sk_sp<SkImage> lut_;
};
}  // namespace vecto::renderer
