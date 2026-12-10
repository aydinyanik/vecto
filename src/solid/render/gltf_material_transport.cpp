#include "vecto/core/shader_program.hpp"
#include "gltf_material_transport.hpp"
#include "solid_resource_store.hpp"
#include "display.hpp"
#include "artwork_conversion.hpp"
#include "host_artwork.hpp"
#include "artwork_raster.hpp"
#include "primary_composition.hpp"
#include "color.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/image_io/texture_pixels.hpp"
#include <algorithm>
#include <optional>
#include <cmath>
#include <mutex>
#include <unordered_map>
namespace vecto::solid {
namespace {
// The immutable evaluator map is its content revision. Keep it alive with the upload so
// pointer reuse cannot alias a different revision. Existing CPU/CUDA texture residency
// retains this conversion across scene updates; weak entries do not grow a second cache.
unsigned field_texture(const std::shared_ptr<const core::MaterialFieldMap>& map,Scene& scene,SolidResourceStore& resources,
    const std::shared_ptr<const CanvasTexture>& baked) {
  if(!map->width || !map->height || map->width>512 || map->height>512 || map->bounds.empty())
    throw std::runtime_error("Invalid Material Field map");
  const auto key="field:"+std::to_string(reinterpret_cast<std::uintptr_t>(map.get()))+":"+std::to_string(unsigned(scene.rendering_space));
  std::shared_ptr<const CanvasTexture> image=baked;
  if(!image)if(const auto found=resources.source_textures.find(key);found!=resources.source_textures.end())image=found->second.lock();
  const auto count=artwork_chain_texels(map->width,map->height);
  if(!image || std::ranges::find(scene.textures,image)==scene.textures.end()) {
    std::size_t used=0;
    for(const auto& t:scene.textures) {
      if(scene.primary && (t==scene.primary->prefix || t==scene.primary->receiver_backdrop))continue;
      if(!t->source_data)used+=artwork_chain_texels(t->width,t->height);
    }
    if(count>scene.texel_budget || used>scene.texel_budget-count)
      throw std::runtime_error("Material Field textures exceed layer texture budget");
  }
  if(!image) {
    std::erase_if(resources.source_textures,[](const auto& item){return item.second.expired();});
    auto converted=std::make_shared<CanvasTexture>();
    converted->width=map->width;converted->height=map->height;converted->rendering_space=scene.rendering_space;
    converted->field_source=map;
    converted->host_reservation=resources.ledger->reserve(RenderAllocation::textures,count*sizeof(Pixel));
    // Raw normalized float data: no color conversion, association or F16 clipping.
    // Retain the shared complete-chain texture representation; Field sampling uses level zero.
    converted->pixels.reserve(count);
    const auto u=map->cpu_pixels(),v=map->cpu_pixels(1),r=map->cpu_pixels(2);
    for(std::size_t i=0;i<u->size();++i)converted->pixels.push_back({u->at(i),v->at(i),r->at(i),1});
    std::size_t offset=0;
    for(unsigned w=map->width,h=map->height;w>1 || h>1;) {
      const auto next=converted->pixels.size();const auto nw=(w+1)/2,nh=(h+1)/2;
      for(unsigned y=0;y<nh;++y)for(unsigned x=0;x<nw;++x) {
        float value=0,value_v=0;
        for(unsigned j=0;j<2;++j)for(unsigned i=0;i<2;++i) {
          const auto& pixel=converted->pixels[offset+std::min(2*y+j,h-1)*w+std::min(2*x+i,w-1)];
          value+=pixel.r*.25f;value_v+=pixel.g*.25f;
        }
        converted->pixels.push_back({value,value_v,0,1});
      }
      offset=next;w=nw;h=nh;
    }
    image=converted;resources.source_textures[key]=image;
  }
  auto found=std::ranges::find(scene.textures,image);
  if(found==scene.textures.end()){scene.textures.push_back(image);found=scene.textures.end()-1;}
  return unsigned(found-scene.textures.begin());
}
// The size of an encoded texture. Every scene update asks for every model texture, so the header
// is read once per content identity; the few bytes per entry are dropped when thousands collect.
std::array<std::uint32_t,2> inspected_size(const std::string& identity,std::span<const std::uint8_t> encoded) {
  static std::mutex mutex;
  static std::unordered_map<std::string,std::array<std::uint32_t,2>> sizes;
  {
    std::lock_guard lock(mutex);
    if(const auto found=sizes.find(identity);found!=sizes.end())return found->second;
  }
  const auto size=image_io::inspect_texture(encoded);
  std::lock_guard lock(mutex);
  if(sizes.size()>=4096)sizes.clear();
  return sizes[identity]={size.width,size.height};
}
// A texture side `level` mip levels down (each level halves it, rounding up, never below one).
unsigned reduced_side(unsigned side,unsigned level) {
  for(unsigned skipped=0;skipped<level && side>1;++skipped)side=(side+1)/2;
  return side;
}
std::shared_ptr<const CanvasTexture> texture(std::span<const std::uint8_t> encoded,const std::string& revision,bool color,
    Scene& scene,SolidResourceStore& resources,const core::GltfTextureBinding& binding) {
  // A layer over its texture budget stores every model texture some levels smaller: that is
  // another stored texture than the full one.
  const unsigned level=scene.source_texture_level;
  const auto key=revision+":"+std::to_string(color)+":"+std::to_string(unsigned(scene.rendering_space))+":"+std::to_string(level);
  if (const auto found=resources.source_textures.find(key);found!=resources.source_textures.end())
    if (auto retained=found->second.lock()) return retained;
  std::erase_if(resources.source_textures,[](const auto& item){return item.second.expired();});
  auto size=image_io::inspect_texture(encoded);
  if (size.width>8192 || size.height>8192) throw std::runtime_error("glTF material texture exceeds 8192 pixels");
  std::size_t count=0;
  for(unsigned w=size.width,h=size.height;;w=(w+1)/2,h=(h+1)/2) {count+=std::size_t(w)*h;if(w==1 && h==1)break;}
  std::size_t used=0;for(const auto& t:scene.textures)if(t->source_data)used+=std::size_t(t->width)*t->height;
  const auto base=std::size_t(size.width)*size.height;
  const auto stored=std::size_t(reduced_side(size.width,level))*reduced_side(size.height,level);
  if(stored>scene.source_pixel_budget || used>scene.source_pixel_budget-stored) throw std::runtime_error("glTF material textures exceed layer texture budget");
  auto result=std::make_shared<CanvasTexture>();result->rendering_space=scene.rendering_space;result->source_data=true;
  result->host_reservation=resources.ledger->reserve(RenderAllocation::textures,count*sizeof(SourcePixel));
  auto staging=resources.ledger->reserve(RenderAllocation::staging,std::size_t(size.width)*32);
  result->width=size.width;result->height=size.height;result->source_pixels.reserve(count);
  const auto linear=[](float c) {return c<=.04045f ? c/12.92f : std::pow((c+.055f)/1.055f,2.4f);};
  if(color && binding.image) {
    auto color_staging=resources.ledger->reserve(RenderAllocation::staging,base*16);
    const auto decoded=image_io::decode_color_texture(encoded,static_cast<image_io::InputSpace>(binding.image_input_space),static_cast<image_io::InputAlpha>(binding.image_alpha));
    size=decoded.size;result->width=size.width;result->height=size.height;
    for(const auto& p:decoded.rgba)result->source_pixels.push_back({half_bits(p[0]),half_bits(p[1]),half_bits(p[2]),half_bits(p[3])});
  } else image_io::decode_texture_rows(encoded,[&](std::uint32_t,std::span<const std::array<float,4>> row) {
    for(const auto& p:row) result->source_pixels.push_back({half_bits(color?linear(p[0]):p[0]),half_bits(color?linear(p[1]):p[1]),half_bits(color?linear(p[2]):p[2]),half_bits(p[3])});
  });
  std::size_t offset=0;
  for(unsigned w=size.width,h=size.height;w>1 || h>1;) {
    const auto next=result->source_pixels.size();const auto nw=(w+1)/2,nh=(h+1)/2;
    for(unsigned y=0;y<nh;++y)for(unsigned x=0;x<nw;++x) {
      Pixel sum{};for(unsigned j=0;j<2;++j)for(unsigned i=0;i<2;++i) {
        const auto p=result->source_pixels[offset+std::min(2*y+j,h-1)*w+std::min(2*x+i,w-1)];
        sum.r+=half_float(p.r)*.25f;sum.g+=half_float(p.g)*.25f;sum.b+=half_float(p.b)*.25f;sum.a+=half_float(p.a)*.25f;
      }
      result->source_pixels.push_back({half_bits(sum.r),half_bits(sum.g),half_bits(sum.b),half_bits(sum.a)});
    }
    offset=next;w=nw;h=nh;
  }
  // The chain was built from the full image; the stored texture starts `level` levels down.
  std::size_t dropped=0;
  for(unsigned skipped=0;skipped<level && (result->width>1 || result->height>1);++skipped) {
    dropped+=std::size_t(result->width)*result->height;
    result->width=(result->width+1)/2;result->height=(result->height+1)/2;
  }
  if(dropped) {
    result->source_pixels.erase(result->source_pixels.begin(),result->source_pixels.begin()+std::ptrdiff_t(dropped));
    result->source_pixels.shrink_to_fit();
    result->host_reservation=resources.ledger->reserve(RenderAllocation::textures,result->source_pixels.size()*sizeof(SourcePixel));
  }
  resources.source_textures[key]=result;return result;
}
}
namespace {
// A Material graph's program (docs/features/shader-graph.md 7.2) into the scene-wide buffers.
// Each bound surface appends its own copy: programs are a few hundred words.
void bind_shader_program(Material& material,const core::ShaderProgram& program,const SolidFrameObject& object,Scene& scene) {
  const auto& words=program.words;
  const auto at=std::uint32_t(scene.shader_words.size());
  scene.shader_words.insert(scene.shader_words.end(),words.begin(),words.end());
  material.program=at;
  material.program_words=std::uint32_t(words.size());
  material.pool=std::uint32_t(scene.shader_pool.size()/4);
  material.pool_rows=std::uint32_t(program.pool.size()/4);
  scene.shader_pool.insert(scene.shader_pool.end(),program.pool.begin(),program.pool.end());
  // Object Info Random: stable per object across sessions (its UUID text), never per frame.
  std::uint32_t h=2166136261u^object.instance;
  for(const char c:object.owner.text())h=(h^std::uint8_t(c))*16777619u;
  h=h*747796405u+2891336453u;h=((h>>((h>>28u)+4u))^h)*277803737u;h=(h>>22u)^h;
  material.object_random=float(h>>8u)*(1.f/16777216.f);
}
// The tag's Field map on the program's UV inputs (decision D5): the decoded ranges, the tag's
// own scale, offset and rotation, and the artboard-to-map placement source_local_mapping reads.
// The material transform stays identity: a graph computes its own coordinates.
void bind_field_mapping(SurfaceMap& target,const core::ResolvedSurfaceMaterial& resolved,unsigned field,unsigned scale_field) {
  const auto& map=*resolved.field_map;
  target.field_texture=field;
  target.field_scale_texture=scale_field;
  if(scale_field!=~0u) {
    for(unsigned i=0;i<2;++i) {
      const auto [low,high]=map.scale->decoded(i);
      target.field_scale_minimum[i]=float(low);
      target.field_scale_extent[i]=float(high-low);
    }
  }
  const auto [u_low,u_high]=map.decoded(0);
  const auto [v_low,v_high]=map.decoded(1);
  const auto [r_low,r_high]=map.decoded(2);
  target.field_minimum=float(u_low);
  target.field_extent=float(u_high-u_low);
  target.field_minimum_v=float(v_low);
  target.field_extent_v=float(v_high-v_low);
  target.field_minimum_rotation=float(r_low);
  target.field_extent_rotation=float(r_high-r_low);
  const auto& p=resolved.document_from_artboard;
  const auto& b=map.bounds;
  const float rows[]{float(p.a/b.width),float(p.c/b.width),float((p.tx-b.x)/b.width),
      float(p.b/b.height),float(p.d/b.height),float((p.ty-b.y)/b.height)};
  std::copy(std::begin(rows),std::end(rows),target.field_from_artboard);
}
}
void SourceTextureSizes::add(const SolidFrameObject& object) {
  // The same textures bind_gltf_material stores through texture(), under the same identity.
  const auto* resolved=solid_frame_surface(object);
  if(!resolved || !resolved->program)return;
  static const core::GltfSource no_source{};
  const auto& mesh_source=object.gltf ? *object.gltf->source : no_source;
  const auto& source=resolved->texture_source ? *resolved->texture_source : mesh_source;
  for(const auto& slot:resolved->program_textures) {
    const auto& binding=slot.binding;
    if((!binding.texture && !binding.image) || !binding.artboard.empty())continue;
    const auto descriptor=binding.texture?source.textures.at(*binding.texture):core::GltfTexture{};
    const auto& encoded=binding.image?binding.image->bytes:source.images.at(descriptor.image).encoded;
    auto key=(binding.image?binding.image_revision:source.fingerprint+":"+std::to_string(descriptor.image))+":"+std::to_string(slot.color);
    if(std::ranges::find(seen_,key)!=seen_.end())continue;
    sizes_.push_back(inspected_size(key,encoded));
    seen_.push_back(std::move(key));
  }
}
unsigned SourceTextureSizes::level(std::size_t budget) const noexcept {
  constexpr unsigned kSmallest=13;  // 8192 pixels, the largest side, down to one
  for(unsigned level=0;level<kSmallest;++level) {
    std::size_t pixels=0;
    for(const auto& size:sizes_)pixels+=std::size_t(reduced_side(size[0],level))*reduced_side(size[1],level);
    if(pixels<=budget)return level;
  }
  return kSmallest;
}
void bind_gltf_material(Material& material,const SolidFrameObject& object,Scene& scene,SolidResourceStore& resources,const std::vector<SolidMaterialArtwork>& artwork) {
  // A Material reaches the path tracer only through its graph (shader-graph.md 4.6, 7.2): the
  // program, its texture table and the tag's Mapping on the UV inputs. Its constants come from
  // gltf_surface_material; a surface without a resolved Material or program stays untextured.
  const auto* resolved=solid_frame_surface(object);
  if(!resolved || !resolved->program)return;
  bind_shader_program(material,*resolved->program.program,object,scene);
  static const core::GltfSource no_source{};
  const auto& mesh_source=object.gltf ? *object.gltf->source : no_source;
  const auto& source=resolved->texture_source ? *resolved->texture_source : mesh_source;
  // One program texture slot: its source as the renderers key it, its filters and wrap. The
  // coordinate comes from the program, so the slot takes no tag Mapping.
  const auto bind=[&](SurfaceMap& target,const core::GltfTextureBinding& binding,bool color) {
    target.channel=binding.channel;target.secondary_channel=binding.secondary_channel;
    if(!binding.texture && !binding.image && binding.artboard.empty())return;
    const auto descriptor=binding.texture?source.textures.at(*binding.texture):core::GltfTexture{};
    std::shared_ptr<const CanvasTexture> image;
    if(!binding.artboard.empty()) {
      const auto found=std::ranges::find_if(artwork,[&](const auto& item){return item.owner.text()==binding.artboard;});
      if(found==artwork.end())return;
      const auto& capture=found->texture;
      const auto key="artwork:"+std::to_string(reinterpret_cast<std::uintptr_t>(capture.get()))+":"+std::to_string(color);
      if(const auto cached=resources.source_textures.find(key);cached!=resources.source_textures.end())image=cached->second.lock();
      if(!image) {
        std::erase_if(resources.source_textures,[](const auto& item){return item.second.expired();});
        auto converted=std::make_shared<CanvasTexture>();
        converted->width=capture->width;converted->height=capture->height;
        // Artwork uses float mip storage (or deferred external conversion), not F16 source_pixels.
        converted->rendering_space=scene.rendering_space;
        converted->artwork_mode=color?1u:2u;converted->artwork_source=capture;converted->external=capture->external;
        converted->material_channel=!binding.material_object.empty();
        if(!capture->pixels.empty()) {
          const auto count=std::size_t(capture->width)*capture->height;
          converted->host_reservation=resources.ledger->reserve(RenderAllocation::textures,artwork_chain_texels(capture->width,capture->height)*sizeof(Pixel));
          auto staging=resources.ledger->reserve(RenderAllocation::staging,count*sizeof(Pixel));
          std::vector<std::array<float,4>> rows;rows.reserve(count);
          const auto to709=vecto::color::rgb_transform(vecto::color::rendering_rgb_space(capture->rendering_space),vecto::color::LinearRgbSpace::rec709);
          for(std::size_t i=0;i<count;++i) {
            const auto p=capture->pixels[i];const auto rgb=convert_rgb({p.r,p.g,p.b},to709);
            rows.push_back({artwork_slot_channel(rgb.x,p.a,converted->artwork_mode),artwork_slot_channel(rgb.y,p.a,converted->artwork_mode),artwork_slot_channel(rgb.z,p.a,converted->artwork_mode),p.a});
          }
          // Values are already straight Rec.709/data; identity-space mip builder.
          HostArtworkLevels levels(capture->width,capture->height,capture->rendering_space,false,true);
          levels.rows(0,rows);converted->pixels=std::move(levels).finish();
        }
        image=converted;resources.source_textures[key]=image;
      }
    } else {
      const auto& encoded=binding.image?binding.image->bytes:source.images.at(descriptor.image).encoded;
      const auto revision=binding.image?binding.image_revision:source.fingerprint+":"+std::to_string(descriptor.image);
      image=texture(encoded,revision,color,scene,resources,binding);
    }
    auto found=std::find(scene.textures.begin(),scene.textures.end(),image);
    if(found==scene.textures.end()){
      std::size_t used=0;
      for(const auto& t:scene.textures) {
        if(scene.primary && (t==scene.primary->prefix || t==scene.primary->receiver_backdrop))continue;
        if(t->source_data==image->source_data && !t->material_channel)
          used+=t->source_data?std::size_t(t->width)*t->height:artwork_chain_texels(t->width,t->height);
      }
      const auto count=image->source_data?std::size_t(image->width)*image->height:artwork_chain_texels(image->width,image->height);
      const auto budget=image->source_data?scene.source_pixel_budget:scene.texel_budget;
      // A Material channel is outside the layer budget (MAT-013); RenderBudget bounds its memory.
      if(!image->material_channel && (count>budget || used>budget-count))
        throw std::runtime_error("glTF material textures exceed layer texture budget");
      scene.textures.push_back(image);found=scene.textures.end()-1;
    }
    const auto mapping=core::compose_gltf_mapping(binding,&descriptor,core::GltfMapping{});
    target.texture=unsigned(found-scene.textures.begin());target.uv=mapping.uv;target.strength=float(binding.strength);
    target.derive_tangent=binding.derive_tangent;
    std::copy(mapping.transform.begin(),mapping.transform.end(),target.transform);
    std::copy(mapping.normal_orientation.begin(),mapping.normal_orientation.end(),target.normal_orientation);
    target.min_filter=descriptor.min_filter;target.mag_filter=descriptor.mag_filter;target.wrap_s=mapping.wrap_s;target.wrap_t=mapping.wrap_t;
  };
  // The program's texture table (shader-graph.md 7.2), slot for slot.
  material.program_maps=std::uint32_t(scene.shader_maps.size());
  material.program_map_count=std::uint32_t(resolved->program_textures.size());
  for(const auto& texture:resolved->program_textures) {
    SurfaceMap map;
    bind(map,texture.binding,texture.color);
    scene.shader_maps.push_back(map);
  }
  // The tag's Mapping on the UV inputs: its transform, scale, offset, rotation and UV set.
  auto& mapping=material.program_mapping;
  const auto tag=core::compose_gltf_mapping(core::GltfTextureBinding{},nullptr,resolved->mapping);
  std::copy(tag.transform.begin(),tag.transform.end(),mapping.transform);
  for(unsigned i=0;i<2;++i) {
    mapping.tag_scale[i]=float(resolved->mapping.scale[i]);
    mapping.tag_offset[i]=float(resolved->mapping.offset[i]);
  }
  mapping.tag_rotation=float(resolved->mapping.rotation);
  material.program_uv_set=resolved->mapping.uv>=0?std::uint32_t(resolved->mapping.uv):~0u;
  if(!resolved->field_map)return;
  // The tag's Field mapping drives that transform per hit (decision D5).
  if(std::ranges::none_of(scene.mapping_fields,[&](const auto& value){return value.tag==resolved->tag.handle();}))
    scene.mapping_fields.push_back({resolved->tag.handle(),resolved->field_map,resolved->document_from_artboard});
  std::shared_ptr<const CanvasTexture> baked;
  for(const auto& item:artwork)if(item.owner==resolved->tag && item.texture->field_source==resolved->field_map)baked=item.texture;
  const auto field=field_texture(resolved->field_map,scene,resources,baked);
  std::shared_ptr<const CanvasTexture> baked_scale;
  const auto scale_map=resolved->field_map->scale;
  if(scale_map)for(const auto& item:artwork)if(item.owner==resolved->tag && item.texture->field_source==scale_map)baked_scale=item.texture;
  const auto scale_field=scale_map?field_texture(scale_map,scene,resources,baked_scale):~0u;
  bind_field_mapping(mapping,*resolved,field,scale_field);
}
}
