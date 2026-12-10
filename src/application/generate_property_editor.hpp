#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"

namespace vecto::core {

[[nodiscard]] ActionResult apply_generate_property_edit(
    GenerateModifierIntent& generate, const PropertyEdit& edit);

}  // namespace vecto::core
