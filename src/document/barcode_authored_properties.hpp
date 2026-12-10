#pragma once

#include <span>

namespace vecto::core {
struct AuthoredProperty;
[[nodiscard]] std::span<const AuthoredProperty> barcode_authored_properties();
}
