#pragma once
#include "vecto/core/lens_flare.hpp"
#include <set>
#include <string>

namespace vecto::core {
struct Json;
// Element identity, order, kind, name, group membership and ramp stop identity, and
// group identity and name are structural; their values are decoded by the
// lens_flare_element / lens_flare_ramp_stop / lens_flare_group records.
[[nodiscard]] bool read_lens_flare_structure(const Json& effect, LensFlareSettings&, std::set<std::string>& identities);
// A response curve's profile point pattern
// ("effect.*.lens_flare.element.*.<curve>.point.*.").
[[nodiscard]] std::string lens_flare_curve_pattern(const LensFlareCurve&);
// The occluder slots: IDs and objects (document references are validated later).
[[nodiscard]] bool read_lens_flare_occluders(const Json& effect, std::vector<LensFlareOccluder>&,
                                             std::set<std::string>& identities);
}
