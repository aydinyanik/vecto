#pragma once

#include "vecto/core/document_primitives.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Stable intent reference. Keys are points/<tag UUID>, members/<resource UUID>,
// or generated/<semantic output>. Evaluated indices are never serialized here.
struct SelectionSetRef final {
  Uuid owner;
  std::string key;
  friend bool operator==(const SelectionSetRef&, const SelectionSetRef&) = default;
};

// Disposable membership on canonical path elements (the endpoint and its
// attached handles). A boundary is a range of elements, never a spatial region.
struct EvaluatedSelection final {
  SelectionSetRef selection;
  std::size_t first{};
  std::size_t end{};
  friend bool operator==(const EvaluatedSelection&, const EvaluatedSelection&) = default;
};

inline bool valid_selection_set_ref(const SelectionSetRef& ref) noexcept {
  if (!is_uuid_v7(ref.owner.text())) return false;
  if (ref.key.starts_with("points/") || ref.key.starts_with("members/") || ref.key.starts_with("characters/"))
    return is_uuid_v7(std::string_view{ref.key}.substr(ref.key.find('/') + 1));
  return ref.key.starts_with("generated/") && ref.key.size() > 10 && ref.key.size() <= 80;
}

}  // namespace vecto::core
