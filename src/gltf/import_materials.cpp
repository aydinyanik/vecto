#include "import_context.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core::gltf_detail {
namespace {
GltfTextureBinding binding(const cgltf_texture_view& view,const cgltf_data& data) {
  GltfTextureBinding result;
  if (!view.texture) return result;
  result.texture=std::size_t(view.texture-data.textures); result.uv=unsigned(view.texcoord); result.strength=view.scale;
  if (view.has_transform) {
    const auto& t=view.transform; result.offset={t.offset[0],t.offset[1]}; result.scale={t.scale[0],t.scale[1]}; result.rotation=t.rotation;
    if (t.has_texcoord) result.uv=unsigned(t.texcoord);
  }
  require(result.uv<2,"glTF material requires unsupported texture coordinate set");
  for (double f:{result.offset[0],result.offset[1],result.scale[0],result.scale[1],result.rotation,result.strength})
    require(std::isfinite(f),"Nonfinite glTF texture binding");
  return result;
}
}
void extract_materials(ImportContext& c,const cgltf_data& data) {
  auto& out=c.source;
  require(data.materials_count<=10000 && data.images_count<=c.limits.images && data.textures_count<=c.limits.images*4,"glTF material/texture count exceeds limit");
  c.resize(out.materials,data.materials_count); c.resize(out.images,data.images_count); c.resize(out.textures,data.textures_count);
  for (std::size_t i=0;i<data.images_count;++i) {
    c.check(); const auto& image=data.images[i]; auto& v=out.images[i]; v.name=c.name(image.name); v.mime=c.name(image.mime_type);
    require(v.mime.empty() || v.mime=="image/png" || v.mime=="image/jpeg","Only PNG/JPEG glTF textures are supported");
    v.encoded=c.image_bytes(image);
    const bool png=v.encoded.size()>=8 && v.encoded[0]==137 && v.encoded[1]=='P' && v.encoded[2]=='N' && v.encoded[3]=='G';
    const bool jpeg=v.encoded.size()>=3 && v.encoded[0]==255 && v.encoded[1]==216 && v.encoded[2]==255;
    require(png || jpeg,"glTF texture is not a supported PNG/JPEG image");
  }
  for (std::size_t i=0;i<data.textures_count;++i) {
    const auto& t=data.textures[i]; auto& v=out.textures[i]; require(t.image,"glTF texture has no supported image fallback");
    v.image=std::size_t(t.image-data.images);
    if (t.sampler) {
      v.min_filter=t.sampler->min_filter?int(t.sampler->min_filter):9987; v.mag_filter=t.sampler->mag_filter?int(t.sampler->mag_filter):9729;
      v.wrap_s=int(t.sampler->wrap_s); v.wrap_t=int(t.sampler->wrap_t);
    }
  }
  for (std::size_t i=0;i<data.materials_count;++i) {
    const auto& m=data.materials[i]; auto& v=out.materials[i]; v.name=c.name(m.name);
    const auto& p=m.pbr_metallic_roughness;
    std::copy_n(p.base_color_factor,4,v.base_color.begin()); v.metallic=p.metallic_factor; v.roughness=p.roughness_factor;
    std::copy_n(m.emissive_factor,3,v.emissive.begin());
    if (m.has_emissive_strength) for (auto& value:v.emissive) value*=m.emissive_strength.emissive_strength;
    v.double_sided=m.double_sided; v.unlit=m.unlit; v.alpha_cutoff=m.alpha_cutoff;
    // KHR_materials_clearcoat, _transmission and _ior factors (their textures are not read),
    // limited to the Surface ranges. glTF has no subsurface factor: it keeps its default.
    const auto limited=[](float value,float low,float high,float fallback) {
      return std::isfinite(value) ? std::clamp(value,low,high) : fallback;
    };
    if (m.has_clearcoat) v.coat=limited(m.clearcoat.clearcoat_factor,0.f,1.f,0.f);
    if (m.has_transmission) v.transmission=limited(m.transmission.transmission_factor,0.f,1.f,0.f);
    if (m.has_ior) v.ior=limited(m.ior.ior,1.f,3.f,1.5f);
    v.alpha=m.alpha_mode==cgltf_alpha_mode_mask?GltfAlpha::mask:m.alpha_mode==cgltf_alpha_mode_blend?GltfAlpha::blend:GltfAlpha::opaque;
    v.base_map=binding(p.base_color_texture,data); v.metal_rough_map=binding(p.metallic_roughness_texture,data);
    v.normal_map=binding(m.normal_texture,data); v.emissive_map=binding(m.emissive_texture,data); v.occlusion_map=binding(m.occlusion_texture,data);
    for (float value:v.base_color) require(std::isfinite(value) && value>=0 && value<=1,"glTF base color out of range");
    for (float value:v.emissive) require(std::isfinite(value) && value>=0,"glTF emission out of range");
    require(std::isfinite(v.metallic) && v.metallic>=0 && v.metallic<=1 && std::isfinite(v.roughness) && v.roughness>=0 && v.roughness<=1,
            "glTF metallic/roughness out of range");
    require(std::isfinite(v.alpha_cutoff) && v.alpha_cutoff>=0,"Invalid glTF alpha cutoff");
  }
}
}
