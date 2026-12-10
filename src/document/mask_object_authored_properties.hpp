#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptors of a Mask object's authored properties (mask.*, mask_object.hpp).
// Modes, Invert and the Source hold until the next key; Strength and Feather clamp.
[[nodiscard]] std::span<const AuthoredProperty> mask_object_authored_properties() noexcept;

}  // namespace vecto::core
