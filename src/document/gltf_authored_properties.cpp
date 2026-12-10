#include "gltf_authored_properties.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/gltf_intent.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <type_traits>
#include <vector>
namespace vecto::core {
namespace {
const ImageIntent* reference(const Document& document,const Uuid& owner) noexcept {
  const auto* image=document.raster.find_image(owner);return image && image->gltf?image:nullptr;
}
template<class Spec,class Value,bool Store>
bool assign(const PropertyBinding& binding,Document& document,const Uuid& owner,const AnimationValue& value) {
  const auto* source=reference(document,owner);if(!source)return false;
  const auto& spec=*static_cast<const Spec*>(binding.property->context);
  auto updated=std::get<Value>(value);
  if constexpr(std::is_same_v<Value,double> || std::is_same_v<Value,std::int64_t>) updated=std::clamp(updated,spec.minimum,spec.maximum);
  // Source addresses are revision-bound Step indices. Missing source data keeps
  // authored values intact; the source job reports unavailable identities.
  if constexpr(std::is_same_v<Value,std::int64_t> && !Store) {
    if(source->gltf_source) {
      const auto& data=*source->gltf_source;
      if(spec.id=="gltf.scene" && std::size_t(updated)>=data.scenes.size())return false;
      if(spec.id=="gltf.clip" && updated>=0 && std::size_t(updated)>=data.clips.size())return false;
      if(spec.id=="gltf.imported_camera" && updated>=0 &&
          (std::size_t(updated)>=data.nodes.size() || !data.nodes[std::size_t(updated)].camera))return false;
    }
  }
  if constexpr(Store) {spec.member(*document.mutable_find<ImageIntent>(owner)->gltf)=updated;return true;}
  else {auto image=*source;spec.member(*image.gltf)=updated;return document.raster.replace_image(owner,image);}
}
template<class Spec,class Value>
AuthoredProperty make_property(const Spec& spec,AnimationValueType type) {
  AuthoredProperty property{spec.id,type};property.context=&spec;
  property.step=std::is_same_v<Value,bool> || std::is_same_v<Value,std::int64_t>;
  if constexpr(std::is_same_v<Value,double> || std::is_same_v<Value,std::int64_t>) {
    property.minimum=double(spec.minimum);property.maximum=double(spec.maximum);property.clamp=true;
  }
  property.read=[](const PropertyBinding& binding,const Document& document,const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* image=reference(document,owner);if(!image)return std::nullopt;
    return static_cast<const Spec*>(binding.property->context)->read(*image->gltf);
  };
  property.write=assign<Spec,Value,false>;property.store=assign<Spec,Value,true>;return property;
}
AuthoredProperty camera_property() {
  AuthoredProperty property{"gltf.native_camera",AnimationValueType::optional_reference};property.step=true;
  property.read=[](const PropertyBinding&,const Document& document,const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* image=reference(document,owner);if(!image)return std::nullopt;return image->gltf->native_camera;
  };
  property.write=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
    const auto* source=reference(document,owner);if(!source)return false;const auto& id=std::get<std::string>(value);
    if(!id.empty() && !camera_of(document,Uuid{id}))return false;
    auto image=*source;image.gltf->native_camera=id;return document.raster.replace_image(owner,image);
  };
  property.store=[](const PropertyBinding&,Document& document,const Uuid& owner,const AnimationValue& value) {
    if(!reference(document,owner))return false;
    document.mutable_find<ImageIntent>(owner)->gltf->native_camera=std::get<std::string>(value);return true;
  };return property;
}
}
std::span<const AuthoredProperty> gltf_authored_properties() {
  static const auto properties=[] {
    std::vector<AuthoredProperty> result;
    for(const auto& spec:gltf_number_specs())result.push_back(make_property<GltfNumberSpec,double>(spec,AnimationValueType::number));
    for(const auto& spec:gltf_bool_specs())result.push_back(make_property<GltfBoolSpec,bool>(spec,AnimationValueType::boolean));
    for(const auto& spec:gltf_integer_specs())result.push_back(make_property<GltfIntegerSpec,std::int64_t>(spec,AnimationValueType::integer));
    for(const auto& spec:gltf_color_specs())result.push_back(make_property<GltfColorSpec,Color>(spec,AnimationValueType::color));
    result.push_back(camera_property());return result;
  }();return properties;
}
}
