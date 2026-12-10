#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// A layer's Weight and Enabled (animation_layer.*). They use the control pass: the composer
// reads their tracks in scene time, and no sample ever writes them to a snapshot.
[[nodiscard]] std::span<const AuthoredProperty> animation_layer_authored_properties() noexcept;

}  // namespace vecto::core
