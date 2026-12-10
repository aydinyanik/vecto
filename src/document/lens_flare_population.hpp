#pragma once
#include "vecto/core/evaluated_lens_flare.hpp"
#include <span>

namespace vecto::core {
// The population lights' layout (LF-4a). With `rank_lights` it keeps the Max Lights
// brightest members and marks Fast's glow-only lights; without it (Bright Spots, whose
// brightness is only known on the GPU) every member is kept and laid out fully.
void layout_population_lights(EvaluatedLensFlare&, const LensFlareSettings&, std::span<const LensFlareMember>,
                              double seconds, bool rank_lights);
} // namespace vecto::core
