#pragma once

#include "vecto/core/editor_types.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace vecto::ui::windows {

std::optional<core::PropertyValue> deformer_choice_default(std::string_view id);

}  // namespace vecto::ui::windows
