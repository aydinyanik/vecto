#pragma once
#include "vecto/core/appearance.hpp"
#include <string>
#include <vector>

namespace vecto::core {
class Document;
// The FX-relative channels ("lens_flare.element.<id>.<field>", ramp stop channels)
// an element patch edits on `target`, whose element is mapped from the patch's
// source FX by ordinal. The shared component keying turns them into keys on
// active tracks or Auto Key; structural fields (name, ramp topology) have none.
[[nodiscard]] std::vector<std::string> lens_flare_element_edit_fields(
    const Document&, const EffectSelection& target, const LensFlareElementPatch&);
// The group channels ("lens_flare.group.<id>.<field>") a group patch edits on
// `target` (group mapped by ordinal); the name is structure.
[[nodiscard]] std::vector<std::string> lens_flare_group_edit_fields(
    const Document&, const EffectSelection& target, const LensFlareGroupPatch&);
} // namespace vecto::core
