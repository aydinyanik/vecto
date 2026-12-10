#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptors of custom properties (custom.<type>.*, custom_property.hpp), one
// per value type. Numbers clamp to the property's own range; Boolean and choice
// values hold until the next key.
[[nodiscard]] std::span<const AuthoredProperty> custom_property_authored_properties() noexcept;

}  // namespace vecto::core
