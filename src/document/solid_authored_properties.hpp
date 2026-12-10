#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptors of a solid tag's authored properties (solid.*, solid_intent.hpp).
// Numbers clamp to their kSolidNumbers range; the mode, direction and smoothing
// names and Angle Limit hold until the next key.
[[nodiscard]] std::span<const AuthoredProperty> solid_authored_properties() noexcept;

}  // namespace vecto::core
