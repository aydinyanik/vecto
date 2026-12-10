#pragma once

#include "vecto/core/editor_types.hpp"

#include <optional>
#include <string_view>

namespace vecto::ui::windows {

// The authored default of a Cloner or Point Generator property, read through
// its descriptor from a default owner; Point Generators have their own defaults.
std::optional<core::PropertyValue> cloner_default_value(std::string_view id, bool points_only);

}  // namespace vecto::ui::windows
