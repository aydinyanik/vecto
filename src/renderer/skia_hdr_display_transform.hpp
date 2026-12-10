#pragma once
#include "hdr_display_mapping.hpp"
#include "include/core/SkRefCnt.h"
#include "include/effects/SkRuntimeEffect.h"

class SkShader;
namespace vecto::renderer {
// HDR-001 GPU presentation: premultiplied linear-sRGB working pixels -> exposure
// -> reference-white scaling and the HdrDisplayMapping shoulder -> premultiplied
// linear output units with unchanged coverage alpha. Replaces the SDR sRGB
// encoding and the ICC monitor transform; the compositor owns calibration.
class SkiaHdrDisplayTransform final {
 public:
  SkiaHdrDisplayTransform();
  [[nodiscard]] sk_sp<SkShader> shader(sk_sp<SkShader> input, float exposure,
                                      const HdrDisplayMapping& mapping) const;
 private:
  sk_sp<SkRuntimeEffect> effect_;
};
}  // namespace vecto::renderer
