#pragma once
#include "vecto/core/authored_property.hpp"
#include <span>
namespace vecto::core {
std::span<const AuthoredProperty> dimension_authored_properties() noexcept;
}
