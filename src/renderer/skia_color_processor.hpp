#pragma once
#include "vecto/color/processor.hpp"
#include "include/core/SkRefCnt.h"
#include "include/effects/SkRuntimeEffect.h"

class SkImage;
class SkShader;
namespace vecto::renderer {
// Construct before painting. Supports only the bundled resource-free sRGB
// processor; resources and arbitrary configurations are deliberately rejected.
class SkiaColorProcessor final {
 public:
  explicit SkiaColorProcessor(const color::Processor& processor);
  [[nodiscard]] sk_sp<SkShader> shader(const sk_sp<SkImage>& input,
                                      float exposure = 0) const;
  // Premultiplied working pixels from a shader (e.g. the ICC-004 proof stage).
  [[nodiscard]] sk_sp<SkShader> shader(sk_sp<SkShader> input, float exposure = 0) const;
 private:
  sk_sp<SkRuntimeEffect> effect_;
};
}  // namespace vecto::renderer
