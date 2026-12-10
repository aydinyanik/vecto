#pragma once
#include "vecto/core/authored_property.hpp"
namespace vecto::core {
[[nodiscard]] std::span<const AuthoredProperty> surface_material_properties() noexcept;
}
