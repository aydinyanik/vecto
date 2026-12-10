#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// Constraint tag channels: constraint_tag.*.<member> (ids[0]: tag) and
// constraint_tag.*.target.*.<member> (ids[1]: target entry), owned by the tag's
// object. Booleans and the space use Step sampling; numbers clamp to their ranges.
[[nodiscard]] std::span<const AuthoredProperty> object_constraint_authored_properties() noexcept;

}  // namespace vecto::core
