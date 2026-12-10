#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/document_properties.hpp"
#include <algorithm>
#include "vecto/core/animation.hpp"
#include <memory>

namespace vecto::core {
// Recovery intent for an explicit editable-key bake; no solver/cache state.
struct PhysicsBakeSource final {
  std::vector<AnimationTrack> tracks; // absent transform channels stay absent on Unbake
  friend bool operator==(const PhysicsBakeSource&, const PhysicsBakeSource&) = default;
};
struct PhysicsCloneBake final {
  std::string path;
  TransformIntent base; // Authored Cloner-local rigid pose; placement/topology stays procedural.
  friend bool operator==(const PhysicsCloneBake&,const PhysicsCloneBake&)=default;
};
struct PhysicsBakeIntent final {
  Uuid owner;
  std::int32_t first{}, last{};
  bool stale{};
  std::shared_ptr<const PhysicsBakeSource> source;
  std::vector<PhysicsCloneBake> clones{}; // Sorted by occurrence path.
  friend bool operator==(const PhysicsBakeIntent& a,const PhysicsBakeIntent& b) {
    return a.owner==b.owner && a.first==b.first && a.last==b.last && a.stale==b.stale && a.clones==b.clones &&
        (a.source==b.source || (a.source && b.source && *a.source==*b.source));
  }
};
inline std::string clone_bake_property(std::string_view path,std::string_view channel) {
  return "physics.clone."+std::string(path)+"."+std::string(channel);
}
inline bool valid_clone_bake_path(std::string_view path) {
  if(path.empty()||path.size()>4096||path.front()=='/'||path.back()=='/')return false;
  char previous{};for(char c:path){if((c<'0'||c>'9')&&c!='/')return false;if(c=='/'&&previous=='/')return false;previous=c;}
  return true;
}
template<class Bake> auto clone_bake_number(Bake& bake,std::string_view property)
    -> decltype(&bake.clones.front().base.rotation) {
  if(!property.starts_with("physics.clone."))return nullptr;
  const auto end=property.find(".transform.",14);if(end==std::string_view::npos)return nullptr;
  const auto path=property.substr(14,end-14),channel=property.substr(end+1);
  const auto at=std::ranges::lower_bound(bake.clones,path,{},&PhysicsCloneBake::path);
  if(at==bake.clones.end()||at->path!=path)return nullptr;
  if(channel==kTransformPositionX)return &at->base.position.x;
  if(channel==kTransformPositionY)return &at->base.position.y;
  if(channel==kTransformRotation)return &at->base.rotation;
  return nullptr;
}
inline bool physics_bake_channel(const PhysicsBakeIntent& bake,std::string_view property) {
  return bake.clones.empty()?(property==kTransformPositionX||property==kTransformPositionY||property==kTransformRotation)
      :clone_bake_number(bake,property)!=nullptr;
}
} // namespace vecto::core
