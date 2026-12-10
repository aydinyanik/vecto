#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>

namespace vecto::ui::windows {

// True when an appearance owner (an object, or a Style definition through the
// objects using it) repeats with a wrap area: it is nested inside a Pattern or lies on
// a seamless artboard. Controls that only act there (FX Wrap Edges, Seamless noise)
// show only then; a Pattern's own appearance is not inside itself.
inline bool appearance_owner_wraps(const core::Document& document, const core::Uuid& owner) {
  const auto wraps = [&document](const core::Uuid& object) {
    for (auto parent = document.parent_of(object); parent; parent = document.parent_of(*parent)) {
      const auto* group = document.find_group(*parent);
      if (group && group->pattern) return true;
    }
    const auto* board = document.owning_artboard(object);
    return board && board->seamless != core::ArtboardSeamless::off;
  };
  if (document.appearance.find_style_definition(owner)) {
    return std::ranges::any_of(document.appearance.style_owners(owner), wraps);
  }
  return wraps(owner);
}

}  // namespace vecto::ui::windows
