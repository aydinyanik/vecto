#pragma once

#include "vecto/core/color_commands.hpp"
#include "vecto/core/document.hpp"

#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// SWATCH-001 shared color-edit routing. When every requested target links to one
// swatch (and no local copy is forced), the edit becomes one swatch color edit.
// Otherwise linked targets are made unique in `unlinked` before the local edit.
struct SwatchColorRoute final {
  std::vector<AnimationSample> values;
  std::optional<Document> unlinked;
  std::vector<std::optional<double>> powerless_hues;
};
[[nodiscard]] SwatchColorRoute route_swatch_color_edit(
    const Document& document, std::vector<AnimationSample> values, bool force_local,
    std::span<const ColorComponentHueHint> powerless_hues = {});

}  // namespace vecto::core
