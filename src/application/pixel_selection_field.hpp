#pragma once
// Selection from Field (docs/features/painting-and-animation.md): a Field's
// influence, as its viewport heat map shows it, becomes a pixel selection on a
// Paint Layer's grid. Captured on the UI thread, sampled on a worker.
#include "../evaluation/field_heat_map.hpp"
#include "vecto/core/pixel_selection.hpp"

#include <stop_token>

namespace vecto::core { struct EditorServices; }

namespace vecto::application {

struct FieldSelectionRequest final {
  core::FieldHeatMapRequest heat_map;  // over the domain's world bounds, sampled at most 2048 on the long side
  core::AffineTransform pixels_to_world;
  core::PixelRect domain;
};
// Throws std::runtime_error with a user-facing message when `field` is not a
// Field the CPU can sample here (Growth Fields solve only on the GPU).
[[nodiscard]] FieldSelectionRequest capture_field_selection(const core::EditorServices&, const core::Uuid& field,
                                                            const core::Uuid& layer);
// Coverage = the Field's influence at each pixel center, bilinear between samples.
[[nodiscard]] core::PixelMask field_selection_mask(const FieldSelectionRequest&, std::stop_token = {});

}  // namespace vecto::application
