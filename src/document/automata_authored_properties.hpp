#pragma once
#include "vecto/core/authored_property.hpp"

namespace vecto::core {
[[nodiscard]] std::span<const AuthoredProperty> automata_authored_properties() noexcept;
}
