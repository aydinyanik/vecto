#include "vecto/core/rig_symmetry.hpp"

#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

const std::vector<RigSymmetryPair>& RigSymmetryFamily::all() const noexcept { return document_.rig_symmetry_.values(); }

const RigSymmetryPair* RigSymmetryFamily::pair_of(const Uuid& id) const noexcept {
  const auto& pairs = all();
  const auto found = std::ranges::find_if(pairs, [&](const RigSymmetryPair& pair) { return pair.first == id || pair.second == id; });
  return found == pairs.end() ? nullptr : &*found;
}

std::optional<Uuid> RigSymmetryFamily::partner_of(const Uuid& id) const noexcept {
  const auto* pair = pair_of(id);
  if (!pair) return std::nullopt;
  return pair->first == id ? pair->second : pair->first;
}

bool RigSymmetryFamily::pair(RigSymmetryPair pair) {
  if (pair.first == pair.second || !document_.contains_node(pair.first) || !document_.contains_node(pair.second) ||
      !std::isfinite(pair.reflection.centre.x) || !std::isfinite(pair.reflection.centre.y) ||
      !std::isfinite(pair.reflection.angle))
    return false;
  (void)unpair(pair.first);
  (void)unpair(pair.second);
  document_.rig_symmetry_.push_back(pair);
  return true;
}

bool RigSymmetryFamily::unpair(const Uuid& id) {
  const auto* pair = pair_of(id);
  if (!pair) return false;
  const auto first = pair->first;
  document_.rig_symmetry_.erase_if([&](const RigSymmetryPair& entry) { return entry.first == first; });
  return true;
}

void RigSymmetryFamily::erase_references(const std::function<bool(const Uuid&)>& erased) {
  if (all().empty()) return;
  document_.rig_symmetry_.erase_if([&](const RigSymmetryPair& pair) { return erased(pair.first) || erased(pair.second); });
}

}  // namespace vecto::core
