#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
inline constexpr std::string_view kDeformerNoiseProfilePrefix="noise.remap.point.";
inline std::string deformer_noise_profile_property(const Uuid& point,std::string_view field) {
  return std::string(kDeformerNoiseProfilePrefix)+point.text()+"."+std::string(field);
}
inline void bound_deformer_noise_profile(Document& doc,const Uuid& owner) {
  if(auto* node = doc.mutable_find<BendIntent>(owner);node && node->kind==DeformerKind::noise)
    bound_sampled_profile(node->noise.remap,-1.0,1.0,true,std::nullopt,false);
}
} // namespace vecto::core
