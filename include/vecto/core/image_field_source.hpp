#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"

namespace vecto::core {
[[nodiscard]] inline bool is_image_field_source(const Document& document, const Uuid& id) noexcept {
  const auto* group = document.find_group(id);
  return document.raster.find_image(id) || document.raster.find_paint_layer(id) || (group && group->drawing_sheet);
}
// Optical Flow Field sources: placed videos only.
[[nodiscard]] inline bool is_optical_flow_field_source(const Document& document, const std::optional<Uuid>& id) noexcept {
  const auto* image = id ? document.raster.find_image(*id) : nullptr;
  return image && image->video;
}
}  // namespace vecto::core
