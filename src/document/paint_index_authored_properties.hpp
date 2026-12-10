#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// Indexed Color entry colors (paint.index.<entry>.color, paint_layer.hpp): ordinary
// color channels of a Paint Layer, keyed and linked to swatches like any color.
[[nodiscard]] std::span<const AuthoredProperty> paint_index_authored_properties() noexcept;

}  // namespace vecto::core
