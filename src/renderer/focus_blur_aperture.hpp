#pragma once
// Focus Blur's artwork aperture: the atlas focus_blur_aperture.hlsli reads.

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"

#include <cstdint>

class SkSurface;

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// One F32 image: the mip chain of the artwork's RGB light, its luminance's first moments,
// the fit radius and how far its channels differ. GPU only; nothing is read back.
inline constexpr int kFocusBlurApertureEdge = 256;
inline constexpr int kFocusBlurApertureWidth = kFocusBlurApertureEdge + kFocusBlurApertureEdge / 2;
inline constexpr std::uint32_t kFocusBlurApertureRowBytes = kFocusBlurApertureWidth * 16;

// Builds the atlas from a kFocusBlurApertureEdge square `capture`, whose RGB is optical
// energy (transparent and opaque black contribute zero). Results are cached per capture.
[[nodiscard]] sk_sp<SkImage> focus_blur_aperture_atlas(SkSurface& target, const sk_sp<SkImage>& capture,
                                                       SceneDrawMetrics& metrics);

}  // namespace detail
}  // namespace vecto::renderer
