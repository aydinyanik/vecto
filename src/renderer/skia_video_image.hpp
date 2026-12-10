#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/image_intent.hpp"
class SkCanvas;
class SkImage;
namespace vecto::renderer::detail {
sk_sp<SkImage> video_image(SkCanvas&, const std::shared_ptr<const core::ExternalImage>&);
}
