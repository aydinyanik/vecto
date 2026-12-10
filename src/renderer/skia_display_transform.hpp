#pragma once
#include "vecto/color/display_transform.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include "include/effects/SkRuntimeEffect.h"
#include <memory>

class SkShader;
namespace vecto::renderer {
// GPU form of color::DisplayTransform (ICC-002): the same 3x3 matrix, display clip
// and cube-root-indexed per-channel curve, sampled with explicit nearest texels and
// linear interpolation in the shader. It replaces the sRGB OCIO presentation
// function; it is never chained after it. The curve is a 4096x1 F16 image.
class SkiaDisplayTransform final {
 public:
  explicit SkiaDisplayTransform(std::shared_ptr<const color::DisplayTransform> transform);
  [[nodiscard]] sk_sp<SkShader> shader(const sk_sp<SkImage>& input, float exposure = 0) const;
  // Premultiplied working pixels from a shader (e.g. the ICC-004 proof stage).
  [[nodiscard]] sk_sp<SkShader> shader(sk_sp<SkShader> input, float exposure = 0) const;
  [[nodiscard]] const color::DisplayTransform& transform() const noexcept { return *transform_; }
 private:
  std::shared_ptr<const color::DisplayTransform> transform_;
  sk_sp<SkRuntimeEffect> effect_;
  sk_sp<SkImage> curve_;
};
}  // namespace vecto::renderer
