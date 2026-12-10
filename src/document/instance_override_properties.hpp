#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptor of an Instance's override values (instance.override.<id>,
// instance_overrides.hpp), typed by the value each override holds. Not a record
// field: the Instance's override list serializes the values.
[[nodiscard]] std::span<const AuthoredProperty> instance_override_authored_properties() noexcept;

}  // namespace vecto::core
