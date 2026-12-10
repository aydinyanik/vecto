#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The descriptors of a plain Null's rig shape (null.*, null_display.hpp). Shape,
// Value and Fill hold until the next key; numbers clamp. Saved as the group's Null
// display record, written only when it differs from the defaults.
[[nodiscard]] std::span<const AuthoredProperty> null_display_authored_properties() noexcept;

}  // namespace vecto::core
