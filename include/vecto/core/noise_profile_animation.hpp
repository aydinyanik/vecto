#pragma once
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/appearance.hpp"
#include <utility>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
inline std::string noise_profile_field(const Uuid& point,std::string_view field) {
  return "remap.point."+point.text()+"."+std::string(field);
}
template<class Noise,class Visitor>
bool visit_noise_profile_field(Noise& noise,std::string_view field,Visitor&& visit) {
  constexpr std::string_view prefix="remap.point.";
  if(!field.starts_with(prefix)) return false;
  field.remove_prefix(prefix.size());
  for(auto& point:noise.remap) {
    const auto point_prefix=point.id.text()+".";
    if(field.starts_with(point_prefix)) return visit_profile_animation_field(point,field.substr(point_prefix.size()),
        std::forward<Visitor>(visit),-1.0,1.0);
  }
  return false;
}
// Canonical Fill/Stroke/FX and graph noise share stable remap point addresses.
template <class D> [[nodiscard]] match_const_t<D, ScalarNoiseSettings>* canonical_noise_target_in(D& doc,const Uuid& owner,std::string_view prefix) {
  if(prefix.starts_with("graph.")) {
    if(auto* object=object_in(doc, owner)) for (auto& graph:object->node_graphs)
      for (auto& node:graph.nodes) if(node.kind==PropertyGraphNodeKind::noise &&
          prefix=="graph."+graph.id.text()+"."+node.id.text()+".noise.") return &node.noise;
  } else if(prefix.starts_with("appearance.entry.")) {
    auto* entries=appearance_entries_in(doc, appearance_property_target(doc, owner, prefix));
    if(entries) for (auto& entry:*entries) {
      if(prefix!="appearance.entry."+entry.id.text()+".noise.") continue;
      if(entry.kind==AppearanceEntryKind::stroke && entry.path_length_material &&
          entry.path_length_material->kind==PathLengthMaterialKind::path_length) return &entry.path_length_material->noise;
      // A type track can activate the retained canonical settings while the
      // authored material remains Solid or another non-Noise mode.
      if(entry.kind==AppearanceEntryKind::fill && entry.material.type!=FillMaterialType::unknown &&
          entry.material.type!=FillMaterialType::perlin_fbm && entry.material.type!=FillMaterialType::worley)
        return &entry.material.noise;
    }
  } else if(prefix.starts_with("effect.")) {
    if(auto* effects=effect_entries_in(doc, owner)) for (auto& effect:*effects) {
      if(effect.type==EffectType::noise && prefix=="effect."+effect.id.text()+".noise.") return &effect.noise_texture.noise;
      if(effect.type==EffectType::noise_deform && prefix=="effect."+effect.id.text()+".noise.") return &effect.noise_deform_noise;
      if(effect.type==EffectType::transition && prefix=="effect."+effect.id.text()+".noise.") return &effect.transition_noise;
      if(effect.type==EffectType::organic_flow && prefix=="effect."+effect.id.text()+".noise.") return &effect.organic_flow.noise;
    }
  }
  return nullptr;
}
[[nodiscard]] inline const ScalarNoiseSettings* canonical_noise_target(const Document& doc,const Uuid& owner,std::string_view prefix) { return canonical_noise_target_in(doc, owner, prefix); }
[[nodiscard]] inline ScalarNoiseSettings* mutable_canonical_noise_target(Document& doc,const Uuid& owner,std::string_view prefix) { return canonical_noise_target_in(doc, owner, prefix); }
} // namespace vecto::core
