#pragma once

#include "vecto/core/document_primitives.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace vecto::core {

// Binary authored membership. Sorted identities are independent of point order,
// coordinate spaces, evaluated geometry, weights and future field consumers.
struct PointSelectionTag final {
  Uuid id;
  std::string name{"Point Selection"};
  std::vector<Uuid> members;
  [[nodiscard]] bool contains(const Uuid& anchor) const noexcept {
    return std::ranges::binary_search(members, anchor.text(), {}, &Uuid::text);
  }
  friend bool operator==(const PointSelectionTag&, const PointSelectionTag&) = default;
};

struct PointSelectionTagRef final {
  Uuid owner;
  Uuid tag;
  friend bool operator==(const PointSelectionTagRef&, const PointSelectionTagRef&) = default;
};

enum class PointMembershipAction { replace, add, subtract, toggle, clear, invert };

} // namespace vecto::core
