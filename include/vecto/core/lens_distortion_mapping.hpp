#pragma once
#include "vecto/core/lens_distortion.hpp"
#include "vecto/core/rect_geometry.hpp"

namespace vecto::core {
[[nodiscard]] Rect lens_distortion_output_limit(const LensDistortionSettings&, Rect source) noexcept;
struct EvaluatedEffect;
// Normalized optical-plane coordinates. Inverse follows the regular branch
// connected to the optical center; noninvertible regions have no sample.
[[nodiscard]] std::optional<Point> lens_distortion_map(const LensDistortionSettings&, Point, bool inverse) noexcept;
[[nodiscard]] std::optional<Point> lens_distortion_project(const LensDistortionSettings&, Rect reference, Point source) noexcept;
[[nodiscard]] Rect lens_distortion_effect_bounds(Rect input, const EvaluatedEffect&, AffineTransform) noexcept;
} // namespace vecto::core
