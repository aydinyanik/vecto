#pragma once

// Built-in swatch preset libraries: read-only themed color and gradient sets
// (themes, craft sets, open palettes, CMYK print sets, transparent gradients
// and uiGradients). A preset builds a swatch-only document like a user library;
// using a preset swatch copies it into the document without a library origin.
// Framework-free.

#include "vecto/core/document.hpp"

#include <string_view>
#include <vector>

namespace vecto::core {

struct SwatchPreset final {
  std::string_view name;
  std::string_view category;
};
// Presets in menu order, grouped by category.
[[nodiscard]] std::vector<SwatchPreset> swatch_presets();
// A swatch-only document with one group named after the preset. Colors are
// Global (Spot for ink sets), gradients are Global with evenly spaced stops.
// Unknown names build an empty document.
[[nodiscard]] Document build_swatch_preset(std::string_view name);

}  // namespace vecto::core
