#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptors of a shadow catcher's authored properties (plane.*, plane_intent.hpp).
// Numbers clamp to their kPlaneNumbers range; Shadows on Transparent Areas holds until
// the next key.
[[nodiscard]] std::span<const AuthoredProperty> plane_authored_properties() noexcept;

}  // namespace vecto::core
