#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/evaluated_effect.hpp"
#include <string>
class SkImage;
class SkShader;
class SkSurface;
class SkRuntimeEffect;
namespace vecto::renderer {struct SceneDrawMetrics;}
namespace vecto::renderer::detail {
// Shared GPU-only building blocks for keyers. Images and scalar matte data use
// the bounded owner-local FX raster, never a full-canvas CPU readback.
sk_sp<SkRuntimeEffect> keying_runtime(const std::string&);
sk_sp<SkShader> keying_image(const sk_sp<SkImage>&);
// Renders a scalar matte into alpha; shaders return premultiplied half4(a).
sk_sp<SkImage> keying_matte(SkSurface&,sk_sp<SkShader>,SceneDrawMetrics&);
// Grow (dilate > 0, erode < 0) acts on alpha with a circular footprint; blur
// keeps the input's channels. Both are in effect-raster pixels.
sk_sp<SkImage> keying_filter(SkSurface&,const sk_sp<SkImage>&,double blur,double grow,SceneDrawMetrics&);
// Morphological band (dilated minus eroded matte) for edge work; null at radius 0.
sk_sp<SkImage> keying_band(SkSurface&,const sk_sp<SkImage>& matte,double radius,SceneDrawMetrics&);
sk_sp<SkImage> keying_source(SkSurface&,const std::shared_ptr<const core::EvaluatedScene>&,
    core::Rect,double scale,core::AffineTransform owner_world,SceneDrawMetrics&);
std::string keying_color_sksl();
} // namespace vecto::renderer::detail
