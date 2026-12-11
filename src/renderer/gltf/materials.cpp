#include "vecto/core/shader_program.hpp"
#include "materials.hpp"
#include "vecto/core/material_field_map.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/color.hpp"
#include "vecto/image_io/texture_pixels.hpp"
#include <filament/Engine.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <math/mat4.h>
#include <math/vec3.h>
#include <math/vec4.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
namespace vecto::renderer::gltf {
namespace {
using namespace filament;
// A program without instructions or outputs: the interpreter packages then shade with the
// Material's constants. Used for a Material whose only varying part would be a constant
// Displacement offset, which only the interpreter packages' vertex stage applies.
std::shared_ptr<const core::ShaderProgram> constant_program() {
  static const auto program=[] {
    auto value=std::make_shared<core::ShaderProgram>();
    const auto end=SG_HEADER_WORDS+SG_SEGMENT_COUNT*SG_SEGMENT_WORDS;
    value->words.assign(end,0u);
    value->words[0]=SG_PROGRAM_MAGIC;
    value->words[1]=SG_PROGRAM_VERSION;
    value->words[9]=end;
    for(std::uint32_t segment=0;segment<SG_SEGMENT_COUNT;++segment) {
      const auto record=SG_HEADER_WORDS+segment*SG_SEGMENT_WORDS;
      value->words[record]=end;
      for(std::uint32_t output=0;output<SG_OUTPUT_COUNT;++output)value->words[record+4+output]=SG_OUTPUT_NONE;
    }
    value->pool.assign(4,0.f);
    value->structure_hash=0x5347303037636f6eull; // "SG007con": no compiled program hashes to it
    return value;
  }();
  return program;
}
// Half floats, the RGBA16F textures' own type: a FLOAT buffer makes the Vulkan backend convert
// it, and that conversion shears any texture whose width is not a power of two (a 900 px wide
// Image Texture drew as diagonal streaks in the viewport while the path tracer was right).
Texture::PixelBufferDescriptor upload(std::vector<std::array<float,4>>&& data) {
  auto owner=std::make_unique<std::vector<core::HalfPixel>>();
  owner->reserve(data.size());
  for(const auto& pixel:data)owner->push_back(core::float_to_half_pixel(pixel));
  Texture::PixelBufferDescriptor descriptor(owner->data(),owner->size()*sizeof((*owner)[0]),Texture::Format::RGBA,Texture::Type::HALF);
  descriptor.setCallback([](void*,std::size_t,void* pointer) {delete static_cast<std::vector<core::HalfPixel>*>(pointer);},owner.release());
  return descriptor;
}
TextureSampler sampler(const core::GltfTexture* texture) {
  TextureSampler result;
  const int min=texture?texture->min_filter:9729,mag=texture?texture->mag_filter:9729;
  switch(min) {
    case 9728: result.setMinFilter(TextureSampler::MinFilter::NEAREST); break;
    case 9729: result.setMinFilter(TextureSampler::MinFilter::LINEAR); break;
    case 9984: result.setMinFilter(TextureSampler::MinFilter::NEAREST_MIPMAP_NEAREST); break;
    case 9985: result.setMinFilter(TextureSampler::MinFilter::LINEAR_MIPMAP_NEAREST); break;
    case 9986: result.setMinFilter(TextureSampler::MinFilter::NEAREST_MIPMAP_LINEAR); break;
    default: result.setMinFilter(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR); break;
  }
  result.setMagFilter(mag==9728?TextureSampler::MagFilter::NEAREST:TextureSampler::MagFilter::LINEAR);
  const auto wrap=[](int value){return value==33071?TextureSampler::WrapMode::CLAMP_TO_EDGE:value==33648?TextureSampler::WrapMode::MIRRORED_REPEAT:TextureSampler::WrapMode::REPEAT;};
  result.setWrapModeS(wrap(texture?texture->wrap_s:10497)); result.setWrapModeT(wrap(texture?texture->wrap_t:10497));
  return result;
}
// The graph packages' Field map slot (decision D5): a tag with a Field map binds the map here
// and its scale map in the next slot, so program slots 6 and 7 read white for it.
constexpr unsigned kFieldSlot=6;
static_assert(kFieldSlot+2==SG_VIEWPORT_TEXTURES);
}
struct Materials::State final {
  filament::Engine& engine;
  const core::GltfSource& source; // Caller owns this source/descriptor table through engine retirement.
  // 0-5 fixed slots (lit/unlit x opaque/mask/blend); 6-11 Material graph interpreters.
  std::array<filament::Material*,12> packages{};
  std::filesystem::path package_folder;
  std::map<std::tuple<std::string,bool,bool,bool,unsigned>,filament::MaterialInstance*> instances;
  std::map<std::pair<std::string,bool>,filament::Texture*> textures;
  std::map<std::string,std::shared_ptr<const core::MaterialFieldMap>> field_holds;
  std::vector<std::string> texture_ids;
  bool keyed_textures{};
  std::size_t generation{};
  std::map<decltype(instances)::key_type,std::size_t> instance_seen;
  std::map<decltype(textures)::key_type,std::size_t> texture_seen;
  filament::Texture* fallback{};
  TextureLoader loader;
  TextureProvider provider;
  FieldProvider field_provider;
  std::vector<LiveArtwork> live;
  const LiveArtwork* live_for(const core::GltfTextureBinding& binding) const {
    if (binding.texture || binding.image || binding.artboard.empty()) return nullptr;
    const auto found = std::ranges::find(live, binding.artboard, &LiveArtwork::artboard);
    return found == live.end() ? nullptr : &*found;
  }
  bool bound(const core::GltfTextureBinding& binding) const {
    return binding.texture || binding.image || live_for(binding);
  }
  filament::Texture* live_texture(const LiveArtwork& artwork, bool color) {
    const auto key = std::pair{"live:" + artwork.identity, color};
    texture_seen[key] = generation;
    if (const auto found = textures.find(key); found != textures.end()) return found->second;
    // Own the map slot before the import transfers a native texture to us.
    const auto slot = textures.emplace(key, nullptr).first;
    try {
      slot->second = artwork.import(color);
    } catch (...) {
      textures.erase(slot);
      texture_seen.erase(key);
      throw;
    }
    if (slot->second) return slot->second;
    textures.erase(slot);
    texture_seen.erase(key);
    return fallback;
  }
  State(filament::Engine& e,const core::GltfSource& s):engine(e),source(s) {}
  ~State() {
    for (const auto& [key,value]:instances) { (void)key; if(value) engine.destroy(value); }
    for (auto* value:packages) if(value) engine.destroy(value);
    for (const auto& [key,value]:textures) { (void)key; if(value) engine.destroy(value); }
    if(fallback) engine.destroy(fallback);
  }
  filament::Material* package(unsigned index) {
    if(packages[index])return packages[index];
    const unsigned graph=index/6,unlit=(index%6)/3,alpha=index%3;
    const auto name=std::string(graph?"shader_":"")+(unlit?"unlit_":"lit_")+std::array{"opaque","mask","blend"}[alpha]+".filamat";
    std::ifstream input(package_folder/name,std::ios::binary|std::ios::ate);
    if (!input || input.tellg()<=0 || input.tellg()>8*1024*1024) throw std::runtime_error("Missing or oversized matching glTF material package");
    std::vector<char> package(std::size_t(input.tellg())); input.seekg(0); input.read(package.data(),std::streamsize(package.size()));
    if (!input) throw std::runtime_error("Cannot read glTF material package");
    auto*& target=packages[index]; target=Material::Builder().package(package.data(),package.size()).build(engine);
    if (!target) throw std::runtime_error("glTF material package build failed");
    return packages[index];
  }
  // A Material graph's surface segment, then its displacement segment (SG-007), as an RG32UI code
  // texture (one texel per instruction, 512 wide), then its fields part (6.6), two words per
  // texel. Shared by every instance with the same structure and Field programs (6.9): a moving
  // Field re-uploads.
  filament::Texture* program_code(const core::ShaderProgram& program,std::uint32_t first,std::uint32_t count,
                                  std::uint32_t displacement_first,std::uint32_t displacement_count) {
    using namespace filament;
    const auto start=std::min<std::size_t>(program.words.size()>9?program.words[9]:program.words.size(),program.words.size());
    const auto fields=program.words.size()-start;
    std::uint64_t fields_hash=1469598103934665603ull;
    for(auto i=start;i<program.words.size();++i)fields_hash=(fields_hash^program.words[i])*1099511628211ull;
    const auto key=std::pair{"program:"+std::to_string(program.structure_hash)+":"+std::to_string(fields_hash),false};
    texture_seen[key]=generation;
    auto& texture=textures[key];
    if(texture)return texture;
    const std::uint32_t texels=count+displacement_count+std::uint32_t((fields+1)/2);
    const std::uint32_t width=512,height=std::max(1u,(texels+width-1)/width);
    texture=Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::RG32UI).build(engine);
    if(!texture)throw std::runtime_error("Material graph code texture allocation failed");
    auto* words=new std::uint32_t[std::size_t(width)*height*2]();
    std::copy_n(program.words.begin()+first,std::size_t(count)*2,words);
    std::copy_n(program.words.begin()+displacement_first,std::size_t(displacement_count)*2,words+std::size_t(count)*2);
    std::copy_n(program.words.begin()+std::ptrdiff_t(start),fields,words+std::size_t(count+displacement_count)*2);
    texture->setImage(engine,0,Texture::PixelBufferDescriptor(words,std::size_t(width)*height*2*sizeof(std::uint32_t),
        Texture::Format::RG_INTEGER,Texture::Type::UINT,[](void* buffer,std::size_t,void*){delete[] static_cast<std::uint32_t*>(buffer);}));
    return texture;
  }
  void program_parameters(filament::MaterialInstance& instance,const core::ShaderProgram& program,
                          const core::SurfaceValues& material,const std::string& identity,bool diced) {
    using namespace filament;
    const auto word=[&](std::size_t index){return index<program.words.size()?program.words[index]:0u;};
    const auto record=SG_HEADER_WORDS+SG_SEGMENT_SURFACE*SG_SEGMENT_WORDS;
    const auto first=word(record),count=std::min(word(record+1),SG_MAX_INSTRUCTIONS);
    if(std::size_t(first)+std::size_t(count)*2>program.words.size())throw std::runtime_error("Malformed Material graph program");
    // Displacement (SG-007): the segment runs in the vertex stage of diced meshes (dicing_mesh.hpp);
    // a constant Displacement moves base vertices by its offset instead.
    const auto displacement=SG_HEADER_WORDS+SG_SEGMENT_DISPLACEMENT*SG_SEGMENT_WORDS;
    const auto displacement_reg=word(displacement+4+SG_OUTPUT_DISPLACEMENT);
    const auto displacement_first=word(displacement);
    const auto displacement_count=displacement_reg<SG_MAX_REGISTERS?std::min(word(displacement+1),SG_MAX_INSTRUCTIONS):0u;
    if(std::size_t(displacement_first)+std::size_t(displacement_count)*2>program.words.size())
      throw std::runtime_error("Malformed Material graph program");
    instance.setParameter("shaderCode",program_code(program,first,count,displacement_first,displacement_count),
        TextureSampler(TextureSampler::MinFilter::NEAREST,TextureSampler::MagFilter::NEAREST));
    instance.setParameter("shaderSegment",math::int2{0,int(count)});
    instance.setParameter("shaderDisplacement",math::int4{int(count),int(displacement_count),
        displacement_count?int(displacement_reg):-1,int(count+displacement_count)});
    instance.setParameter("displacement",math::float4{material.displacement_scale,material.displacement_midlevel,
        diced?0.f:material.displacement_offset,diced && displacement_count?1.f:0.f});
    std::array<int,16> outputs{};outputs.fill(-1);
    for(std::size_t output=0;output<SG_OUTPUT_COUNT;++output) {
      const auto reg=word(record+4+output);outputs[output]=reg<SG_MAX_REGISTERS?int(reg):-1;
    }
    instance.setParameter("shaderOutputs0",math::int4{outputs[0],outputs[1],outputs[2],outputs[3]});
    instance.setParameter("shaderOutputs1",math::int4{outputs[4],outputs[5],outputs[6],outputs[7]});
    instance.setParameter("shaderOutputs2",math::int4{outputs[8],outputs[9],outputs[10],outputs[11]});
    instance.setParameter("shaderOutputs3",math::int4{outputs[12],outputs[13],outputs[14],outputs[15]});
    instance.setParameter("shaderInputs",word(record+3));
    // The pool: the per-frame path for animated Materials, never a texture upload.
    std::array<math::float4,SG_MAX_POOL_ROWS> pool{};
    for(std::size_t row=0;row<pool.size() && row*4+3<program.pool.size();++row)
      pool[row]=math::float4{program.pool[row*4],program.pool[row*4+1],program.pool[row*4+2],program.pool[row*4+3]};
    instance.setParameter("shaderPool",pool.data(),pool.size());
    // Filament world is the path tracer's: document = (x, -y, -z) * 100 (solid/render/scene.hpp).
    instance.setParameter("documentFromWorld",math::mat4f(math::float4{100,0,0,0},math::float4{0,-100,0,0},
        math::float4{0,0,-100,0},math::float4{0,0,0,1}));
    // Object Info Location and Clone Info (5.3) until the caller names the object
    // (Materials::object): the origin, outside any Cloner.
    const float origin[3]{0,0,0};
    const float no_clone[24]{1,1,1,1, 0,0,0,1, 0,1,0,0, 0,0,0,0, 0,0,0,0, 1,1,1,0};
    Materials::object(instance,origin,no_clone);
    // Texture Coordinate (5.3) until the caller names the mesh's box and the camera
    // (Materials::coordinates): Generated 0.5, Object axes 1, this view's own camera.
    const float generated[9]{0,0,0,.5f,.5f,.5f,1,1,1};
    Materials::coordinates(instance,generated,nullptr);
    std::uint32_t h=2166136261u;for(const char c:identity)h=(h^std::uint8_t(c))*16777619u;
    instance.setParameter("objectRandom",float(h>>8u)*(1.f/16777216.f));
    instance.setParameter("baseColor",math::float4{material.base_color[0],material.base_color[1],material.base_color[2],material.base_color[3]});
    instance.setParameter("emission",math::float3{material.emissive[0],material.emissive[1],material.emissive[2]});
    instance.setParameter("metallic",material.metallic);instance.setParameter("roughness",material.roughness);
    instance.setParameter("coat",float(material.coat));
    instance.setParameter("occlusion",1.f);
  }
  // A tag Field map as an RGBA32F texture (offset U, V, rotation), shared while any instance
  // binds it; the provider imports a GPU-resident map instead.
  filament::Texture* field_texture(const std::shared_ptr<const core::MaterialFieldMap>& source_map) {
    using namespace filament;
    const auto& map=*source_map;
    const auto id="field:"+std::to_string(reinterpret_cast<std::uintptr_t>(source_map.get()));
    const auto texture_key=std::pair{id,false};
    texture_seen[texture_key]=generation;
    auto& texture=textures[texture_key];
    if(texture)return texture;
    std::size_t bytes=std::size_t(map.width)*map.height*16;
    for(const auto& entry:field_holds)bytes+=std::size_t(entry.second->width)*entry.second->height*16;
    if(bytes>64*1024*1024)throw std::runtime_error("Material Field texture budget exceeded");
    if(field_provider)texture=field_provider(source_map);
    if(!texture) {
      texture=Texture::Builder().width(map.width).height(map.height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
          .format(Texture::InternalFormat::RGBA32F).build(engine);
      if(!texture)throw std::runtime_error("Material Field texture allocation failed");
      const auto u=map.cpu_pixels(),v=map.cpu_pixels(1),r=map.cpu_pixels(2);
      std::vector<std::array<float,4>> pixels;
      pixels.reserve(u->size());
      for(std::size_t i=0;i<u->size();++i)pixels.push_back({u->at(i),v->at(i),r->at(i),1});
      // Field values keep full precision: FLOAT data for the RGBA32F texture.
      auto owner=std::make_unique<std::vector<std::array<float,4>>>(std::move(pixels));
      Texture::PixelBufferDescriptor descriptor(owner->data(),owner->size()*sizeof((*owner)[0]),
                                                Texture::Format::RGBA,Texture::Type::FLOAT);
      descriptor.setCallback([](void*,std::size_t,void* pointer) {
        delete static_cast<std::vector<std::array<float,4>>*>(pointer);
      },owner.release());
      texture->setImage(engine,0,std::move(descriptor));
    }
    field_holds[id]=source_map;
    return texture;
  }
  // The tag's Field mapping on a graph instance (decision D5): the Field map and its scale map
  // take texture slots kFieldSlot and kFieldSlot + 1, and the interpreter's UV inputs follow
  // the path tracer's source_local_mapping (shader-graph.md 7.3).
  void field_parameters(filament::MaterialInstance& instance,const core::ResolvedSurfaceMaterial& resolved) {
    using namespace filament;
    const auto& map=*resolved.field_map;
    if(!map.width || !map.height || map.width>512 || map.height>512)
      throw std::runtime_error("Invalid Material Field map");
    TextureSampler sampling(TextureSampler::MinFilter::LINEAR,TextureSampler::MagFilter::LINEAR,TextureSampler::WrapMode::CLAMP_TO_EDGE);
    const auto field_name="sgTexture"+std::to_string(kFieldSlot);
    const auto scale_name="sgTexture"+std::to_string(kFieldSlot+1);
    instance.setParameter(field_name.c_str(),field_texture(resolved.field_map),sampling);
    instance.setParameter(scale_name.c_str(),field_texture(map.scale?map.scale:resolved.field_map),sampling);
    const auto* scale=map.scale.get();
    const auto range=[](const core::MaterialFieldMap& value,unsigned channel) {
      const auto [low,high]=value.decoded(channel);
      return std::pair{float(low),float(high-low)};
    };
    const auto su=scale?range(*scale,0):std::pair{0.f,0.f},sv=scale?range(*scale,1):std::pair{0.f,0.f};
    instance.setParameter("fieldScaleRange",math::float4{su.first,su.second,sv.first,sv.second});
    const auto u=range(map,0),v=range(map,1),rotation=range(map,2);
    instance.setParameter("fieldRange",math::float4{u.first,u.second,v.first,v.second});
    instance.setParameter("fieldRotationRange",math::float2{rotation.first,rotation.second});
    instance.setParameter("tagScale",math::float2{float(resolved.mapping.scale[0]),float(resolved.mapping.scale[1])});
    instance.setParameter("tagOffset",math::float2{float(resolved.mapping.offset[0]),float(resolved.mapping.offset[1])});
    instance.setParameter("tagRotation",float(resolved.mapping.rotation));
    const auto& p=resolved.field_lens ? resolved.document_from_artboard : resolved.document_from_film;
    const auto& b=map.bounds;
    const auto& f=resolved.field_artboard_from_film;
    instance.setParameter("fieldFilm0",math::float3{float(f.a),float(f.c),float(f.tx)});
    instance.setParameter("fieldFilm1",math::float3{float(f.b),float(f.d),float(f.ty)});
    const auto lens=resolved.field_lens.value_or(core::TrackingLens{});
    instance.setParameter("fieldLens",math::float4{float(lens.center.x),float(lens.center.y),float(lens.focal),
        resolved.field_lens?float(unsigned(lens.model)+1):0.f});
    instance.setParameter("fieldRadial",math::float3{float(lens.k1),float(lens.k2),float(lens.k3)});
    instance.setParameter("fieldLensLimit",float(std::min(1e30,core::tracking_lens_ideal_limit(lens))));
    instance.setParameter("fieldTangential",math::float2{float(lens.p1),float(lens.p2)});
    const auto projection=resolved.field_projective_from_film.value_or(core::ProjectiveTransform{{p.a,p.c,p.tx,p.b,p.d,p.ty,0,0,1}});
    const auto& h=projection.coefficients;
    instance.setParameter("fieldRow0",math::float3{float((h[0]-b.x*h[6])/b.width),float((h[1]-b.x*h[7])/b.width),float((h[2]-b.x*h[8])/b.width)});
    instance.setParameter("fieldRow1",math::float3{float((h[3]-b.y*h[6])/b.height),float((h[4]-b.y*h[7])/b.height),float((h[5]-b.y*h[8])/b.height)});
    instance.setParameter("fieldRow2",math::float3{float(h[6]),float(h[7]),float(h[8])});
  }
  filament::Texture* texture(const core::GltfSource& origin,const core::GltfTextureBinding& binding,bool color) {
    using namespace filament;
    if (const auto* artwork = live_for(binding)) return live_texture(*artwork, color);
    if (!binding.texture && !binding.image) return fallback;
    const auto descriptor=binding.texture?origin.textures.at(*binding.texture):core::GltfTexture{};
    const bool custom=!binding.image && &origin==&source;
    const auto id=binding.image?binding.image_revision:custom && descriptor.image<texture_ids.size()?texture_ids[descriptor.image]:origin.fingerprint+":"+std::to_string(descriptor.image);
    const auto key=std::pair{id,color};
    texture_seen[key]=generation;
    if (const auto found=textures.find(key);found!=textures.end()) return found->second;
    if (custom && provider) {
      // Own the map slot before the callback transfers a native texture to us.
      const auto slot = textures.emplace(key, nullptr).first;
      try {
        slot->second = provider(descriptor.image, color);
      } catch (...) {
        textures.erase(slot);
        throw;
      }
      if (slot->second) return slot->second;
      textures.erase(slot);
    }
    auto decoded=binding.image && color?image_io::decode_color_texture(binding.image->bytes,
      static_cast<image_io::InputSpace>(binding.image_input_space),static_cast<image_io::InputAlpha>(binding.image_alpha)):
      custom && loader ? loader(descriptor.image,color) : image_io::decode_texture(binding.image?binding.image->bytes:origin.images.at(descriptor.image).encoded);
    if (color && !binding.image && !(custom && loader)) for (auto& pixel:decoded.rgba) for (unsigned axis=0;axis<3;++axis) pixel[axis]=float(core::srgb_to_working(pixel[axis]));
    auto& output=textures.emplace(key,nullptr).first->second;
    output=Texture::Builder().width(decoded.size.width).height(decoded.size.height).levels(0xff)
        .usage(Texture::Usage::UPLOADABLE|Texture::Usage::SAMPLEABLE|Texture::Usage::GEN_MIPMAPPABLE)
        .sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA16F).build(engine);
    if (!output) throw std::runtime_error("glTF material texture allocation failed");
    output->setImage(engine,0,upload(std::move(decoded.rgba)));
    output->generateMipmaps(engine); return output;
  }
};
Materials::Materials(filament::Engine& engine,const core::GltfSource& source,const std::filesystem::path& folder,TextureLoader loader,TextureProvider provider)
    :state_(std::make_unique<State>(engine,source)) {
  using namespace filament; auto& s=*state_;s.loader=std::move(loader);s.provider=std::move(provider);
  s.package_folder=folder;
  for(unsigned index=0;index<6;++index)(void)s.package(index);
  s.fallback=Texture::Builder().width(1).height(1).levels(1).sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA16F).build(engine);
  if (!s.fallback) throw std::runtime_error("glTF default texture allocation failed");
  s.fallback->setImage(engine,0,upload({{1,1,1,1}}));
}
Materials::~Materials()=default;
void Materials::texture_callbacks(TextureLoader loader,TextureProvider provider) {state_->loader=std::move(loader);state_->provider=std::move(provider);}
void Materials::field_provider(FieldProvider provider) {state_->field_provider=std::move(provider);}
void Materials::live_artwork(std::vector<LiveArtwork> artwork) {state_->live=std::move(artwork);}
void Materials::texture_keys(std::vector<std::string> keys) {state_->texture_ids=std::move(keys);state_->keyed_textures=true;}
void Materials::begin_update() { ++state_->generation; }
void Materials::end_update() {
  auto& s=*state_;
  const auto removed=[&](const auto& key) {
    return s.keyed_textures && key.first.starts_with("artwork:") && std::ranges::find(s.texture_ids,key.first)==s.texture_ids.end();
  };
  const bool removed_texture=std::ranges::any_of(s.textures,[&](const auto& entry){return removed(entry.first) ||
      (entry.first.first.starts_with("field:") && s.texture_seen.at(entry.first)!=s.generation);});
  const auto retire=[&](auto& resources,auto& seen) {
    for(auto it=resources.begin();it!=resources.end();) {
      if(seen.at(it->first)+(removed_texture?0u:1u)<s.generation) {
        s.engine.destroy(it->second);seen.erase(it->first);it=resources.erase(it);
      } else ++it;
    }
  };
  retire(s.instances,s.instance_seen);
  retire(s.textures,s.texture_seen);
  std::erase_if(s.field_holds,[&](const auto& entry) {return !s.textures.contains({entry.first,false});});
  // The current key table is authoritative: source removal releases GPU storage
  // now, even if no later material update occurs. Inactive instances retired above.
  for(auto it=s.textures.begin();it!=s.textures.end();) {
    if(removed(it->first)){s.engine.destroy(it->second);s.texture_seen.erase(it->first);it=s.textures.erase(it);}
    else ++it;
  }
}
std::size_t Materials::instance_count() const {return state_->instances.size();}
void Materials::coordinates(filament::MaterialInstance& instance,const float generated[9],
                            const core::shader::ShaderCamera* camera) {
  using namespace filament;
  if(!instance.getMaterial()->hasParameter("generatedScale"))return;
  instance.setParameter("generatedScale",math::float3{generated[0],generated[1],generated[2]});
  instance.setParameter("generatedOffset",math::float3{generated[3],generated[4],generated[5]});
  instance.setParameter("objectAxes",math::float3{generated[6],generated[7],generated[8]});
  const core::shader::ShaderCamera none{};
  const auto& c=camera?*camera:none;
  const auto* m=c.camera_from_world;
  instance.setParameter("cameraRow0",math::float4{m[0],m[1],m[2],m[3]});
  instance.setParameter("cameraRow1",math::float4{m[4],m[5],m[6],m[7]});
  instance.setParameter("cameraRow2",math::float4{m[8],m[9],m[10],m[11]});
  instance.setParameter("cameraProjection",math::float4{c.projection[0],c.projection[1],c.projection[2],c.projection[3]});
  instance.setParameter("cameraMode",camera?c.mode:0.f);
}
void Materials::object(filament::MaterialInstance& instance,const float position[3],const float clone[24]) {
  using namespace filament;
  if(!instance.getMaterial()->hasParameter("cloneRows"))return;
  instance.setParameter("objectPosition",math::float3{position[0],position[1],position[2]});
  std::array<math::float4,6> rows{};
  for(std::size_t row=0;row<rows.size();++row)
    rows[row]=math::float4{clone[row*4],clone[row*4+1],clone[row*4+2],clone[row*4+3]};
  instance.setParameter("cloneRows",rows.data(),rows.size());
}
std::size_t Materials::field_texture_bytes() const {std::size_t bytes{};for(const auto& entry:state_->field_holds)bytes+=std::size_t(entry.second->width)*entry.second->height*32;return bytes;}
std::size_t Materials::texture_count() const {return state_->textures.size();}
filament::MaterialInstance* Materials::get(const core::ResolvedSurfaceMaterial& resolved,const std::string& identity,bool unlit,bool maps,bool premultiplied,bool diced) {
  using namespace filament;auto& s=*state_;const auto& material=resolved.surface;
  if(!resolved.program && (material.displacement_offset!=0 || material.coat>0)) {
    // A constant Displacement moves the base vertices (SG-007), which only the interpreter
    // packages do: run them with a program that writes no output. A constant Coat likewise:
    // the fixed packages have no clear coat.
    auto moved=resolved;
    moved.program.program=constant_program();
    return get(moved,identity,unlit,maps,premultiplied,false);
  }
  if(!resolved.program) {
    // Every output folds to a constant: the fixed package with the constants only.
    core::GltfMaterial constants;
    constants.base_color=material.base_color;constants.emissive=material.emissive;
    constants.metallic=material.metallic;constants.roughness=material.roughness;
    constants.alpha_cutoff=material.alpha_cutoff;constants.double_sided=material.double_sided;
    constants.unlit=material.unlit;constants.alpha=material.alpha;
    return get(constants,identity,unlit,maps,premultiplied);
  }
  const auto& origin=resolved.texture_source?*resolved.texture_source:s.source;
  unlit=unlit||material.unlit;
  const unsigned alpha=material.alpha==core::GltfAlpha::opaque?0:material.alpha==core::GltfAlpha::mask?1:2;
  // A Material graph (docs/features/shader-graph.md 7.3): one of six interpreter packages.
  const auto key=std::tuple{identity+(diced?"#diced":"#graph"),unlit,maps,premultiplied,alpha};
  s.instance_seen[key]=s.generation;
  auto& instance=s.instances[key];
  if(!instance)instance=s.package(6+(unlit?3:0)+alpha)->createInstance();
  if(!instance)throw std::runtime_error("Material graph instance allocation failed");
  s.program_parameters(*instance,*resolved.program.program,material,identity,diced);
  // The tag's Mapping applies to the UV inputs (5.2); the program computes every coordinate.
  const auto tag=core::compose_gltf_mapping(core::GltfTextureBinding{},nullptr,resolved.mapping);
  instance->setParameter("uvRow0",math::float3{tag.transform[0],tag.transform[1],tag.transform[2]});
  instance->setParameter("uvRow1",math::float3{tag.transform[3],tag.transform[4],tag.transform[5]});
  instance->setParameter("uvSet",resolved.mapping.uv);
  const bool fields=maps && bool(resolved.field_map);
  instance->setParameter("fieldMapping",fields);
  if(fields)s.field_parameters(*instance,resolved);
  // Texture slots (7.3): the first SG_VIEWPORT_TEXTURES have samplers, later slots and
  // missing sources read white (D3; the Material shows the notice). Field mapping holds the
  // last two.
  const unsigned slots=fields?kFieldSlot:SG_VIEWPORT_TEXTURES;
  for(unsigned slot=0;slot<slots;++slot) {
    const auto* texture=slot<resolved.program_textures.size()?&resolved.program_textures[slot]:nullptr;
    // The slot's filters and wrap: from its texture descriptor (layer scenes), else its binding.
    const auto* sampled=texture && texture->binding.texture?&origin.textures.at(*texture->binding.texture):nullptr;
    core::GltfTexture descriptor=sampled?*sampled:core::GltfTexture{};
    if(texture) {
      const auto wrap=core::compose_gltf_mapping(texture->binding,sampled,{});
      descriptor.wrap_s=wrap.wrap_s;descriptor.wrap_t=wrap.wrap_t;
    }
    const auto name="sgTexture"+std::to_string(slot);
    instance->setParameter(name.c_str(),texture && maps?s.texture(origin,texture->binding,texture->color):s.fallback,
        sampler(&descriptor));
  }
  instance->setDoubleSided(material.double_sided);
  instance->setCullingMode(material.double_sided ? MaterialInstance::CullingMode::NONE : MaterialInstance::CullingMode::BACK);
  if(alpha==2){instance->setParameter("coverageEnabled",false);instance->setParameter("coverageSample",0u);instance->setParameter("coverageSeed",0u);instance->setParameter("coverageFirstHit",false);}
  if(alpha==1)instance->setMaskThreshold(std::min(material.alpha_cutoff,1.f));
  return instance;
}
filament::MaterialInstance* Materials::get(const core::GltfMaterial& material,const std::string& identity,bool unlit,bool maps,bool premultiplied) {
  using namespace filament;auto& s=*state_;const auto& origin=s.source;
  unlit=unlit||material.unlit;
  const unsigned alpha=material.alpha==core::GltfAlpha::opaque?0:material.alpha==core::GltfAlpha::mask?1:2;
  const auto key=std::tuple{identity,unlit,maps,premultiplied,alpha};
  s.instance_seen[key]=s.generation;
  auto& instance=s.instances[key];
  if(!instance)instance=s.package((unlit?3:0)+alpha)->createInstance();
  if (!instance) throw std::runtime_error("glTF material instance allocation failed");
  auto color=material.base_color;
  if (alpha==1 && material.alpha_cutoff>1) color[3]=0;
  instance->setParameter("baseColor",math::float4{color[0],color[1],color[2],color[3]});
  instance->setParameter("emission",math::float3{material.emissive[0],material.emissive[1],material.emissive[2]});
  instance->setParameter("metallic",material.metallic); instance->setParameter("roughness",material.roughness);
  instance->setParameter("normalScale",float(maps && s.bound(material.normal_map)?material.normal_map.strength:0));
  instance->setParameter("occlusionStrength",float(material.occlusion_map.strength));
  instance->setDoubleSided(material.double_sided);
  // The packages are built double-sided, which turns their culling off, and setDoubleSided(false)
  // leaves it off: back faces would draw with unflipped normals. A single-sided surface shows
  // none, as the path tracer skips them (solid::source_backface).
  instance->setCullingMode(material.double_sided ? MaterialInstance::CullingMode::NONE
                                                 : MaterialInstance::CullingMode::BACK);
  if (alpha==2) {instance->setParameter("coverageEnabled",false);instance->setParameter("coverageSample",0u);instance->setParameter("coverageSeed",0u);instance->setParameter("coverageFirstHit",false);}
  if (alpha==2 && unlit) instance->setParameter("premultiplied",premultiplied);
  if (alpha==1) instance->setMaskThreshold(std::min(material.alpha_cutoff,1.f));
  const auto bind=[&](const char* prefix,const core::GltfTextureBinding& binding,bool srgb) {
    const std::string name(prefix); const auto* t=binding.texture?&origin.textures.at(*binding.texture):nullptr;
    const auto mapping=core::compose_gltf_mapping(binding,t);
    auto descriptor=t?*t:core::GltfTexture{};descriptor.wrap_s=mapping.wrap_s;descriptor.wrap_t=mapping.wrap_t;
    instance->setParameter((name+"Texture").c_str(),maps?s.texture(origin,binding,srgb):s.fallback,sampler(&descriptor));
    const auto& m=mapping.transform;
    instance->setParameter((name+"Row0").c_str(),math::float3{m[0],m[1],m[2]});
    instance->setParameter((name+"Row1").c_str(),math::float3{m[3],m[4],m[5]});
    instance->setParameter((name+"UV").c_str(),int(mapping.uv));
  };
  if(!unlit) {
    instance->setParameter("metalChannel",int(material.metal_rough_map.channel));
    instance->setParameter("roughChannel",int(material.metal_rough_map.secondary_channel));
    instance->setParameter("occlusionChannel",int(material.occlusion_map.channel));
    const auto& b=material.normal_map;
    const auto mapped=core::compose_gltf_mapping(b,b.texture?&origin.textures.at(*b.texture):nullptr);
    const auto& n=mapped.normal_orientation;
    instance->setParameter("normalDeriveTangent",b.derive_tangent);
    instance->setParameter("normalOrientation",math::float4{n[0],n[1],n[2],n[3]});
  }
  bind("base",material.base_map,true); bind("metalRough",material.metal_rough_map,false); bind("normal",material.normal_map,false);
  bind("emissive",material.emissive_map,true); bind("occlusion",material.occlusion_map,false);
  return instance;
}
}
