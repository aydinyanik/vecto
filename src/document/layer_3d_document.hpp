#pragma once

#include "vecto/core/layer_3d_family.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/animation_value.hpp"

#include <string>

namespace vecto::core {
// Document lifecycle validation also checks uniqueness and role ownership.
[[nodiscard]] bool valid_layer_3d_state(const Document&);
// Complete authoring candidates must own each 3D role; finite() also accepts staging documents.
[[nodiscard]] bool valid_layer_3d_scene_intent(const Document&, std::string* error = nullptr);
[[nodiscard]] bool copy_layer_3d_intent_and_tracks(
    const Document& source, Document& destination, const Uuid& source_owner, const Uuid& destination_owner);
[[nodiscard]] bool valid_object_blend_key(
    const Document&, const Uuid& owner, std::string_view property, const AnimationValue&);
}  // namespace vecto::core
