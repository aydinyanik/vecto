#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// A clip's Blend In and Blend Out (animation_clip.*), in scene frames. They use the control pass:
// the composer reads their tracks in scene time, and no sample ever writes them to a snapshot.
[[nodiscard]] std::span<const AuthoredProperty> animation_clip_authored_properties() noexcept;

}  // namespace vecto::core
