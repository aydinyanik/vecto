#pragma once
// Document-internal helpers for the 3D tags of objects (solid tags, shadow catcher
// planes, area lights) and the layer 3D settings.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/solid_color.hpp"  // rendering_colors_fit for copy validation

namespace vecto::core {
class Document;

// Copies the 3D tags `source` carries in `from` onto `target` in `to` (duplicate,
// paste, transfer); false when `to` refuses one (including a base color outside its
// rendering space; copied keys are checked with rendering_colors_fit).
[[nodiscard]] bool copy_3d_tags(const Document& from, const Uuid& source, Document& to, const Uuid& target);
// Every 3D tag is valid, owned by a suitable object and the only 3D role of its owner;
// layer settings are valid, unique per eligible Group; the rendering space is known.
[[nodiscard]] bool valid_3d_state(const Document&);
}  // namespace vecto::core
