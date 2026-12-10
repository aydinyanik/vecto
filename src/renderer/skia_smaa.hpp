#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
namespace vecto::renderer::detail {
// SMAA 1x: input RG stores west/north edges, output RGBA stores boundary weights.
[[nodiscard]] sk_sp<SkShader> smaa_weights_shader(const sk_sp<SkImage>& edges,
                                                int search_steps, int diagonal_steps);
}
