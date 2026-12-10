#pragma once

#include "transform_handle_widget.hpp"
#include "vecto/core/spectral_refraction.hpp"
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <string>
#include <vector>

namespace vecto::ui::windows {
// Exactly three handles for one active component; the light list is never packed
// into the canvas' fixed effect-handle array.
struct SpectralRefractionHandleLayout final {
  std::array<core::Point, 3> points;
  static constexpr std::array handles{TransformHandle::spectral_position,
      TransformHandle::spectral_direction, TransformHandle::spectral_width};
};
[[nodiscard]] SpectralRefractionHandleLayout spectral_refraction_handles(
    const core::SpectralLight&, core::AffineTransform owner_to_world, double view_scale);
[[nodiscard]] std::vector<std::string> spectral_handle_properties(const core::Uuid&, TransformHandle);
[[nodiscard]] core::SpectralLightPatch spectral_handle_reset(
    const core::Uuid& effect, const core::Uuid& light, TransformHandle);
[[nodiscard]] core::SpectralLightPatch spectral_handle_patch(const core::Uuid& effect,
    const core::SpectralLight& start, const core::SpectralLight& current, TransformHandle,
    core::Point delta, double angle_delta);
}
