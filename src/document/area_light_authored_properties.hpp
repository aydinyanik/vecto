#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptors of an area light's authored properties (area_light.*,
// area_light_intent.hpp). Numbers clamp to their kAreaLightNumbers range; Scrim holds
// until the next key.
[[nodiscard]] std::span<const AuthoredProperty> area_light_authored_properties() noexcept;

}  // namespace vecto::core
