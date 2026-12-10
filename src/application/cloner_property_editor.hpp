#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/cloner_intent.hpp"

namespace vecto::core {

[[nodiscard]] ActionResult apply_cloner_property_edit(
    PointGenerationIntent& cloner, const PropertyEdit& edit);

}  // namespace vecto::core
