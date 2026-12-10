#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// The Breakable channels of a Rigid Body tag (physics.fracture.*, physics_fracture.hpp).
// A particle system's own Physics tag does not carry them. Numbers clamp; integral
// counts, Breakable and Pattern hold until the next key. Saved in the rigid body record.
[[nodiscard]] std::span<const AuthoredProperty> fracture_authored_properties() noexcept;

}  // namespace vecto::core
