#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/light_effect.hpp"

namespace vecto::core {
struct DrawItem;

// Map authored offset vectors into the FX owner's local raster coordinates.
[[nodiscard]] AffineTransform shadow_offset_basis(ShadowSpace space,
                                                  AffineTransform owner_to_world) noexcept;
void bind_shadow_space(DrawItem& item);
} // namespace vecto::core
