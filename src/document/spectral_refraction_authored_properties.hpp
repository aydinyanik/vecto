#pragma once
#include "vecto/core/authored_property.hpp"
#include <span>

namespace vecto::core {
[[nodiscard]] std::span<const AuthoredProperty> spectral_refraction_authored_properties();
}
