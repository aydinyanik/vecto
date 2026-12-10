#pragma once
#include "vecto/core/spectral_refraction.hpp"
#include <set>

namespace vecto::core {
struct Json;
// Component identity/order is structural; values are decoded by AuthoredRecord.
[[nodiscard]] bool read_spectral_light_structure(const Json&, SpectralRefractionSettings&, std::set<std::string>&);
}
