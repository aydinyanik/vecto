#pragma once
#include "vecto/core/color.hpp"
#include <cstdint>
#include <string>
#include <variant>

namespace vecto::core {
using AnimationValue = std::variant<double, std::int64_t, bool, std::string, Color>;
}
