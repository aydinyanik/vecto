#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
class SkImage;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> lens_distortion_shader(const core::EvaluatedEffect&, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, double input_scale = 1);
// Shader overload permits a raw, affine film input without resampling it before
// applying the shared optical equation. Coordinates are relative to bounds.
[[nodiscard]] sk_sp<SkShader> lens_distortion_shader(const core::EvaluatedEffect&, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality, const sk_sp<SkShader>& input);
// `input_scale`: the input image's pixels per shader pixel (1: the same grid; below 1: a reduced-resolution
// layer of the same region, the camera lens's outer levels, skia_camera_lens.cpp).
}
