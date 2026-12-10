#pragma once

#include <string_view>

namespace vecto::core {

// Properties the inspector lists when only part of the selection carries them.
[[nodiscard]] bool partial_selection_property(std::string_view id) noexcept;

}  // namespace vecto::core
