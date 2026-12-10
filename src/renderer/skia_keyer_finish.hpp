#pragma once
#include "skia_keying.hpp"
namespace vecto::renderer::detail {
struct KeyerImages final {
  sk_sp<SkImage> input,plate,raw,pre,matte,band,solid,garbage;
};
sk_sp<SkShader> keyer_finish(const core::EvaluatedEffect&,core::Rect,double scale,int channel,const KeyerImages&);
} // namespace vecto::renderer::detail
