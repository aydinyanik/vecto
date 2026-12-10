#include "vecto/core/rig_name_match.hpp"

#include "vecto/core/document.hpp"

#include <algorithm>

namespace vecto::core {

RigNameMatcher::RigNameMatcher(const Document& target, const std::vector<Uuid>& scope) : target_(target) {
  for (const auto& id : scope) {
    auto& named = named_[std::string(target.name_of(id))];
    if (std::ranges::find(named, id) == named.end()) named.push_back(id);
  }
}

RigNameMatch RigNameMatcher::match(const Document& source, const Uuid& object) const {
  RigNameMatch result;
  const auto found = named_.find(std::string(source.name_of(object)));
  if (found == named_.end()) return result;
  if (found->second.size() == 1) {
    result.match = found->second.front();
    return result;
  }
  const auto above = source.parent_of(object);
  std::optional<Uuid> only;
  bool several = false;
  for (const auto& candidate : found->second) {
    const auto parent = target_.parent_of(candidate);
    if (above && parent && source.name_of(*above) == target_.name_of(*parent)) {
      several = only.has_value();
      if (several) break;
      only = candidate;
    }
  }
  if (only && !several) result.match = only;
  else result.candidates = found->second;
  return result;
}

}  // namespace vecto::core
