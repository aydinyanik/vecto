#pragma once
#include "vecto/core/authored_property.hpp"
#include <span>

namespace vecto::core {
// Lens Flare element channels by element ID (effect.*.lens_flare.element.*.<field>)
// and its ramp stops (effect.*.lens_flare.element.*.stop.*.offset|color), and group
// channels by group ID (effect.*.lens_flare.group.*.<field>, LF-2b). The
// Light and Look channels live in the shared FX field table.
[[nodiscard]] std::span<const AuthoredProperty> lens_flare_authored_properties();
}
