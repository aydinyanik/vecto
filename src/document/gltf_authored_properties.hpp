#pragma once
#include "vecto/core/authored_property.hpp"
#include <span>
namespace vecto::core {
[[nodiscard]] std::span<const AuthoredProperty> gltf_authored_properties();
}
