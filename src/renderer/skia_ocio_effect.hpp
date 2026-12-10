#pragma once
#include "include/core/SkRefCnt.h"
#include "include/effects/SkRuntimeEffect.h"
#include "vecto/color/ocio_transform.hpp"
class SkImage;
class SkShader;
namespace vecto::renderer {
class SkiaOcioEffect final {
 public:
  explicit SkiaOcioEffect(color::OcioShader);
  sk_sp<SkShader> shader(const sk_sp<SkImage>&) const;
 private:
  sk_sp<SkRuntimeEffect> effect_;
  std::vector<std::pair<std::string, sk_sp<SkShader>>> textures_;
};
namespace detail {
sk_sp<SkShader> ocio_effect_shader(core::EffectType, const core::OcioEffectSettings&, const sk_sp<SkImage>&);
}
} // namespace vecto::renderer
