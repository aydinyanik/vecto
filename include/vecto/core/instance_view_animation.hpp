#pragma once
// INSTANCE-002 view-node fields animate through their Instance's override tracks.
#include "vecto/core/animation.hpp"
#include "vecto/core/editor_types.hpp"

namespace vecto::core {
class Document;

// The track address a field of a selected view node shows and keys: its Instance's
// override track when the field is overridden, else the source property it follows.
[[nodiscard]] AnimationPropertyAddress view_animation_address(const Document&, const SelectionState&,
                                                              const AnimationPropertyAddress&);

}  // namespace vecto::core
