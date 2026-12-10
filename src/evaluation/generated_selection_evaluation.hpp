#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/generated_selection_outputs.hpp"

namespace vecto::core {

inline void select_generated_member(DrawItem& item, const GenerateModifierIntent& owner,
                                     std::uint32_t occurrence) {
  if (!item.path || owner.cloner_components.empty()) return;
  const auto member = "occurrence:" + std::to_string(occurrence);
  for (const auto& resource : owner.cloner_components)
    if (resource.kind == ComponentResourceKind::selection_set &&
        resource.domain != ComponentDomain::curve_segment &&
        std::ranges::find(resource.member_ids, member) != resource.member_ids.end())
      item.instance_selections.push_back({owner.id, "members/" + resource.id.text()});
}

inline void select_generated_instances(std::vector<DrawItem>& items, const GenerateModifierIntent& owner) {
  if (!owner.selection_outputs.result) return;
  for (auto& item : items) item.instance_selections.push_back({owner.id, "generated/result"});
}

inline void select_draw_items(std::vector<DrawItem>& items, const GenerateModifierIntent& owner,
                              const std::string& key) {
  if (!generated_selection_enabled(owner, key)) return;
  for(auto& item:items) if(item.path) {
    auto path=std::make_shared<CanonicalPath>(*item.path);
    select_path(*path,owner.id,key);
    item.path=std::move(path);
  }
}

}  // namespace vecto::core
