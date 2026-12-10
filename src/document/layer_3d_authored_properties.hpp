#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// All thirteen settings require an existing layer record. Numbers clamp to their
// kLayer3DNumbers range; Denoise, Environment and Shadow Quality use Step sampling.
[[nodiscard]] std::span<const AuthoredProperty> layer_3d_authored_properties() noexcept;

}  // namespace vecto::core
