#pragma once
#include "include/core/SkRefCnt.h"
class SkRuntimeEffect;
namespace vecto::renderer::detail {
// Shared color structure tensor for image-directed filters. Input is linear working RGB.
[[nodiscard]] sk_sp<SkRuntimeEffect> image_structure_tensor_runtime();
}
