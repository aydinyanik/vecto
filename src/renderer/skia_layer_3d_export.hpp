#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/rendering_space.hpp"
#include <array>
#include <memory>
class SkImage;
namespace vecto::solid {struct CanvasTexture;}
namespace vecto::renderer {
[[nodiscard]] std::shared_ptr<const solid::CanvasTexture> export_layer_3d_prefix(const sk_sp<SkImage>&,
    core::RenderingSpace,const std::array<unsigned char,16>& device);
}
