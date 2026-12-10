#pragma once
#include "vecto/core/authored_property.hpp"
#include <span>

namespace vecto::core {
// Gaussian Splat reference properties ("splat.*"), read and written on ImageIntent::splat.
[[nodiscard]] std::span<const AuthoredProperty> splat_authored_properties();
}  // namespace vecto::core
