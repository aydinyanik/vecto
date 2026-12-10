#include "vecto/core/shader_program.hpp"
#include "vecto/platform/environment.hpp"
#include "artwork_import.hpp"
#include <cstdio>
#include <cstdlib>
#include "solid/render/solid_frame_input.hpp"
#include "solid/render/wireframe_edges.hpp"
#include "solid/geometry/mesh_wire_edges.hpp"
#include "layer_scene.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "card_partition.hpp"
#include "geometry.hpp"
#include "dicing_scheduler.hpp"
#include "materials.hpp"
#include "layer_environment.hpp"
#include "artwork_conversion.hpp"
#include "frame_platform.hpp"
#include "solid/render/external_artwork.hpp"
#include "solid/render/color.hpp"
#include "solid/render/primary_composition.hpp"
#include "solid/render/ray_camera.hpp"
#include <filament/Engine.h>
#include <filament/Scene.h>
#include <filament/RenderableManager.h>
#include <filament/TransformManager.h>
#include <filament/LightManager.h>
#include <filament/Texture.h>
#include <utils/EntityManager.h>
#include <glm/gtc/packing.hpp>
#include <math/mat4.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filament/Camera.h>
#include <numbers>
#include <map>
#include <tuple>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <filament/MaterialInstance.h>
#include <stdexcept>
namespace vecto::renderer::gltf {
namespace {
using namespace filament;
constexpr auto no_fragment=std::numeric_limits<std::size_t>::max();
math::float3 vector(solid::Vec3 v) {return {v.x,v.y,v.z};}
core::GltfPrimitive primitive(const solid::Mesh& mesh) {
  core::GltfPrimitive result;result.has_tangents=!mesh.surface.empty() && std::ranges::all_of(mesh.surface,[](const auto& v){return v.tangent[3]!=0;});result.uv_sets=mesh.surface.empty()?0:3;
  const auto expand=[&](core::GltfVertex& vertex,std::uint32_t index) {
    if(!mesh.surface.empty()) {
      const auto& s=mesh.surface[index];for(unsigned i=0;i<4;++i){vertex.tangent[i]=s.tangent[i];vertex.color[i]=s.color[i];}
      for(unsigned uv=0;uv<2;++uv)for(unsigned axis=0;axis<2;++axis)vertex.uv[uv][axis]=s.uv[uv][axis];
    }
    for(unsigned axis=0;axis<3;++axis) {
      if(!result.bounds.valid)result.bounds.minimum[axis]=result.bounds.maximum[axis]=vertex.position[axis];
      else {result.bounds.minimum[axis]=std::min(result.bounds.minimum[axis],double(vertex.position[axis]));result.bounds.maximum[axis]=std::max(result.bounds.maximum[axis],double(vertex.position[axis]));}
    }
    result.bounds.valid=true;
  };
  if(mesh.normal_triangles.empty() && mesh.normals.size()==mesh.vertices.size() && (mesh.surface.empty() || mesh.surface.size()==mesh.vertices.size())) {
    // Shared position/normal/surface indices (glTF meshes) stay indexed: a
    // triangle soup triples the vertices to upload and tangent-frame per pose.
    result.vertices.resize(mesh.vertices.size());result.indices.reserve(mesh.triangles.size()*3);
    for(std::uint32_t i=0;i<mesh.vertices.size();++i) {
      auto& vertex=result.vertices[i];const auto p=mesh.vertices[i];const auto n=mesh.normals[i];
      vertex.position={p.x,p.y,p.z};vertex.normal={n.x,n.y,n.z};expand(vertex,i);
    }
    for(const auto t:mesh.triangles)result.indices.insert(result.indices.end(),{t.a,t.b,t.c});
    return result;
  }
  result.vertices.reserve(mesh.triangles.size()*3);result.indices.reserve(mesh.triangles.size()*3);
  for(std::size_t face=0;face<mesh.triangles.size();++face) {
    const auto t=mesh.triangles[face];const std::array indices{t.a,t.b,t.c};
    const auto n=mesh.normal_triangles.empty()?t:mesh.normal_triangles[face];const std::array normals{n.a,n.b,n.c};
    auto normal=cross(vector(mesh.vertices[t.b])-vector(mesh.vertices[t.a]),vector(mesh.vertices[t.c])-vector(mesh.vertices[t.a]));
    normal=length(normal)>0?normalize(normal):math::float3{0,0,1};
    for(unsigned corner=0;corner<3;++corner) {
      core::GltfVertex vertex;const auto index=indices[corner];const auto p=mesh.vertices[index];
      vertex.position={p.x,p.y,p.z};const auto shading=mesh.normals.empty()?normal:vector(mesh.normals[normals[corner]]);
      vertex.normal={shading.x,shading.y,shading.z};expand(vertex,index);
      result.indices.push_back(static_cast<std::uint32_t>(result.vertices.size()));result.vertices.push_back(vertex);
    }
  }
  return result;
}
Box bounds(const core::GltfBounds& value) {
  math::float3 center{},half{};for(unsigned i=0;i<3;++i){center[i]=float((value.minimum[i]+value.maximum[i])*.5);half[i]=std::max(.001f,float((value.maximum[i]-value.minimum[i])*.5));}return {center,half};
}
core::GltfTextureBinding binding(const solid::SurfaceMap& map,core::GltfSource& source) {
  core::GltfTextureBinding out;out.channel=map.channel;out.secondary_channel=map.secondary_channel;out.derive_tangent=map.derive_tangent;out.uv=map.uv;out.strength=map.strength;if(map.texture==~0u)return out;
  out.texture=source.textures.size();source.textures.push_back({map.texture,map.min_filter,map.mag_filter,map.wrap_s,map.wrap_t});
  const auto* m=map.field_texture==~0u?map.transform:map.material_transform;
  out.evaluated_transform=std::array<float,6>{m[0],m[1],m[2],m[3],m[4],m[5]};
  return out;
}
// The Material graph program the path tracer runs for a solid material (shader-graph.md 7.3),
// or null without one.
std::shared_ptr<const core::ShaderProgram> layer_program(const solid::Scene& input,const solid::Material& material) {
  if(material.program==~0u || material.program_words<SG_HEADER_WORDS ||
     std::size_t(material.program)+material.program_words>input.shader_words.size() ||
     (std::size_t(material.pool)+material.pool_rows)*4>input.shader_pool.size())
    return nullptr;
  auto program=std::make_shared<core::ShaderProgram>();
  const auto words=input.shader_words.begin()+std::ptrdiff_t(material.program);
  program->words.assign(words,words+std::ptrdiff_t(material.program_words));
  const auto pool=input.shader_pool.begin()+std::ptrdiff_t(material.pool)*4;
  program->pool.assign(pool,pool+std::ptrdiff_t(material.pool_rows)*4);
  program->structure_hash=program->words[4]|std::uint64_t(program->words[5])<<32u;
  program->values_hash=program->words[6]|std::uint64_t(program->words[7])<<32u;
  const auto displacement=SG_HEADER_WORDS+SG_SEGMENT_DISPLACEMENT*SG_SEGMENT_WORDS;
  program->displaces=displacement+1<program->words.size() && program->words[displacement+1]!=0u;
  return program;
}
// A solid material whose graph displaces (SG-007): its meshes are diced (dicing_mesh.hpp).
bool layer_displaces(const solid::Scene& input,const solid::Material& material) {
  if(material.canvas_texture!=~0u || material.displacement_scale==0)return false;
  const auto program=layer_program(input,material);
  return program && program->displaces;
}
// FNV-1a over the bytes of trivially copyable values (dicing batch keys).
struct DicingKey final {
  std::uint64_t value{1469598103934665603ull};
  template<class T> DicingKey& operator<<(const T& item) {
    unsigned char bytes[sizeof(T)];
    std::memcpy(bytes,&item,sizeof(T));
    for(const auto byte:bytes)value=(value^byte)*1099511628211ull;
    return *this;
  }
};
// The UV set whose tangent frames a surface needs: a fixed normal map's, UV 0 for a graph
// reading the Tangent input, else 2, the normal-only frames. A graph's frames stay on UV 0 when
// the tag picks UV 1, so a keyed UV set never rebuilds the mesh; the path tracer derives exact
// per-hit tangents on the chosen set (program_tangent), the viewport approximates them.
unsigned tangent_uv(const solid::Scene& input,const solid::Material& material) {
  if(material.canvas_texture!=~0u)return 0;
  const auto& normal=material.normal_map;
  if(normal.texture!=~0u)return normal.derive_tangent?1U-normal.uv:normal.uv;
  const auto inputs=std::size_t(material.program)+SG_HEADER_WORDS+SG_SEGMENT_SURFACE*SG_SEGMENT_WORDS+3;
  if(material.program==~0u || inputs>=input.shader_words.size() ||
     inputs>=std::size_t(material.program)+material.program_words ||
     !(input.shader_words[inputs]&(1u<<SG_INPUT_TANGENT)))
    return 2;
  return 0;
}
}
struct LayerScene::State final {
  filament::Engine& engine;filament::Scene& scene;FramePlatform& platform;
  core::GltfSource descriptors;
  // Per solid material: its Material graph's texture slots (shader-graph.md 7.3), as bindings
  // into `descriptors` like the fixed slots.
  std::vector<std::vector<core::ShaderTextureBinding>> program_textures;
  core::AffineTransform artboard_from_film;
  std::optional<core::TrackingLens> field_lens;
  bool field_projection_changed{};
  // Texture Coordinate's camera (the RayCamera's), and the Material graph instances and their
  // Generated bounds that read it: a camera change updates them (and their capture copies)
  // without rebuilding the scene.
  core::shader::ShaderCamera shader_camera;
  std::map<MaterialInstance*,std::array<float,9>> graph_materials;
  void apply_camera() {
    for(const auto& [instance,generated]:graph_materials)Materials::coordinates(*instance,generated.data(),&shader_camera);
    const auto copies=[&](const auto& table,const auto& source) {
      for(const auto& [key,copy]:table)
        if(const auto found=graph_materials.find(source(key));found!=graph_materials.end())
          Materials::coordinates(*copy,found->second.data(),&shader_camera);
    };
    copies(capture_materials,[](const auto& key){return std::get<0>(key);});
    copies(depth_materials,[](const auto& key){return key.first;});
  }
  std::unique_ptr<Materials> materials;
  struct HeldTexture final {
    std::shared_ptr<const solid::CanvasTexture> texture;
    std::size_t identity{},seen{};
  };
  std::vector<HeldTexture> texture_holds;
  std::size_t texture_generation{},next_texture_identity{};
  // The held mesh keeps pointer identity meaningful: an unchanged sampled mesh
  // skips upload, and a posed mesh with the same topology refills its buffer.
  struct Mesh final {std::unique_ptr<Geometry> geometry;std::shared_ptr<const solid::Mesh> source;Box box;};
  std::map<std::pair<std::uint32_t,unsigned>,Mesh> geometry;
  // The same meshes with one vertex per triangle corner and the Wireframe node's corners
  // (wire_primitive), kept while an instance's Material reads Wireframe.
  std::map<std::pair<std::uint32_t,unsigned>,Mesh> wire_geometry;
  struct FragmentGroup final {std::unique_ptr<Geometry> geometry;std::shared_ptr<const core::GltfPrimitive> source;Box box;unsigned normal_uv{};};
  CardPartition partition;
  std::vector<FragmentGroup> groups;
  std::vector<utils::Entity> entities;
  struct Participant final {utils::Entity entity;std::uint32_t id;bool artwork,transparent;math::float3 center;std::array<math::float3,3> half_axes;std::size_t partition_fragment{no_fragment},primitive{};std::uint32_t paint_tie{};};
  std::vector<Participant> participants;
  struct Actor final {utils::Entity entity;std::uint32_t id;MaterialInstance* material;std::size_t primitives;bool artwork,gltf,transparent,camera,physical,visible{true};
    bool receive{true}; // Receive Shadows (solid::Instance::receive_shadows).
  };
  std::vector<Actor> actors;
  std::map<std::pair<MaterialInstance*,bool>,MaterialInstance*> depth_materials;
  std::map<std::tuple<MaterialInstance*,std::uint32_t,unsigned>,MaterialInstance*> capture_materials;
  void clear_depth(){for(const auto& item:capture_materials)engine.destroy(item.second);capture_materials.clear();for(const auto& item:depth_materials)engine.destroy(item.second);depth_materials.clear();}
  std::unique_ptr<LayerEnvironment> environment;
  // Displacement (SG-007): diced meshes by mesh key, drawn instead of the base meshes of the
  // displacing instances; the instances of the last update that displace; the converted base
  // meshes the plan reads (kept while their solid mesh is the same object).
  struct DicedMesh final {
    std::unique_ptr<Geometry> geometry;
    core::ResourceBudget::Lease charge;
    std::shared_ptr<const solid::Mesh> source; // the base mesh it was diced from
    // A card partition group's dicing: the group primitive it was diced from and the diced
    // triangle range of every base triangle (DicedPrimitive::triangle_offsets).
    std::shared_ptr<const core::GltfPrimitive> group_source;
    std::vector<std::uint32_t> triangle_offsets;
  };
  std::map<std::pair<std::uint32_t,unsigned>,DicedMesh> diced;
  // Translucent card partition groups (by group index) that displace, and their dicings.
  std::vector<std::size_t> displaced_groups;
  std::map<std::size_t,DicedMesh> diced_groups;
  std::vector<std::unique_ptr<Geometry>> retired_diced; // replaced, released by the next update
  std::vector<std::pair<std::pair<std::uint32_t,unsigned>,std::size_t>> displaced;
  struct DicingSource final {std::shared_ptr<const solid::Mesh> mesh;std::shared_ptr<const core::GltfPrimitive> primitive;};
  std::map<std::pair<std::uint32_t,unsigned>,DicingSource> dicing_sources;
  std::unique_ptr<DicingScheduler> dicer=std::make_unique<DicingScheduler>();
  std::uint64_t dicing_key{};
  std::string notice;
  State(filament::Engine& e,filament::Scene& s,FramePlatform& p):engine(e),scene(s),platform(p){}
  void clear(){for(auto e:entities){scene.remove(e);engine.destroy(e);utils::EntityManager::get().destroy(e);}entities.clear();participants.clear();actors.clear();}
  ~State(){dicer.reset();clear();clear_depth();geometry.clear();wire_geometry.clear();diced.clear();diced_groups.clear();environment.reset();}
};
LayerScene::LayerScene(filament::Engine& engine,filament::Scene& scene,FramePlatform& platform,const solid::Scene& input,const solid::RayCamera& camera,const std::filesystem::path& packages,std::optional<core::TrackingLens> lens)
  :state_(std::make_unique<State>(engine,scene,platform)) {
  prepare_partition(input,camera,lens);update(input,packages,true,true);
}
bool LayerScene::prepare_partition(const solid::Scene& input,const solid::RayCamera& camera,std::optional<core::TrackingLens> lens) {
  const core::AffineTransform film{camera.film[0],camera.film[3],camera.film[1],camera.film[4],camera.film[2],camera.film[5]};
  const bool mapping_changed=(state_->artboard_from_film!=film || state_->field_lens!=lens) && !input.mapping_fields.empty();
  state_->field_projection_changed|=mapping_changed;
  state_->field_lens=std::move(lens);
  state_->artboard_from_film=film;
  // Texture Coordinate's Camera and Window follow the camera without a scene update.
  if(std::memcmp(&state_->shader_camera,&camera.shading,sizeof(camera.shading))!=0) {
    state_->shader_camera=camera.shading;
    state_->apply_camera();
  }
  const bool partition_changed=state_->partition.update(input,camera);
  // Opaque meshes need refreshed Field uniforms on crop/resize even when no
  // translucent card partition or document-space Field content changed.
  return partition_changed || mapping_changed;
}
bool LayerScene::shadow_exclusions() const {
  return std::ranges::any_of(state_->actors,[](const auto& actor){return actor.visible && !actor.receive;});
}
void LayerScene::select_participant(const solid::PrimaryRasterSample& sample) {
  auto& s=*state_;auto& manager=s.engine.getRenderableManager();
  for(const auto& actor:s.actors) {
    const bool selected=actor.visible && actor.id==sample.participant;
    const auto instance=manager.getInstance(actor.entity);
    manager.setLayerMask(instance,0xff,(selected || actor.physical)?1:0);
    // Every physical caster shadows the selected participant. Shadow-only draws write
    // neither camera color nor depth, so ordered per-participant resolve owns occlusion.
    manager.setCastShadows(instance,actor.physical);
    if(!selected && !actor.physical)continue;
    MaterialInstance* material{};
    if(selected) {
      auto& copy=s.capture_materials[{actor.material,sample.participant,sample.sample%4}];
      if(!copy) {
        if(s.capture_materials.size()>1024)throw std::runtime_error("Participant capture material capacity exceeded");
        copy=MaterialInstance::duplicate(actor.material);
        if(!copy)throw std::runtime_error("Participant capture material allocation failed");
        copy->setDepthWrite(true);
      }
      if(actor.transparent && !actor.artwork) {
        copy->setParameter("coverageEnabled",true);
        copy->setParameter("coverageSample",sample.sample);
        copy->setParameter("coverageSeed",sample.participant+1u);
        copy->setParameter("coverageFirstHit",!actor.gltf);
      }
      material=copy;
    } else {
      const auto key=std::pair{actor.material,false};
      if(s.depth_materials.size()>=2048 && !s.depth_materials.contains(key))throw std::runtime_error("Participant shadow material capacity exceeded");
      auto& copy=s.depth_materials[key];
      if(!copy){copy=MaterialInstance::duplicate(actor.material);if(!copy)throw std::runtime_error("Participant shadow material allocation failed");copy->setColorWrite(false);copy->setDepthWrite(false);}
      material=copy;
    }
    for(std::size_t i=0;i<actor.primitives;++i)manager.setMaterialInstanceAt(instance,i,material);
  }
  // Valid sampled participants may have no current geometry. Their cleared
  // record remains transparent with the reserved empty-depth sentinel.
}
void LayerScene::select_region(const solid::PrimaryRegionInput* region,const solid::RayCamera& camera) {
  const core::Layer3DRegion* selected=nullptr;
  if(region) {
    if(!region->program || region->id.layer!=region->program->layer ||
        region->id.ordinal>=region->program->regions.size())
      throw std::runtime_error("Filament region does not belong to its primary program");
    selected=&region->program->regions[region->id.ordinal];
    if(selected->id!=region->id || solid::primary_region_key(*region->program,region->id.ordinal)!=region->key)
      throw std::runtime_error("Filament region identity is obsolete");
  }
  auto& manager=state_->engine.getRenderableManager();
  for(auto& actor:state_->actors) {
    actor.visible=actor.camera && (!selected || std::ranges::find(selected->primary_participants,actor.id)!=selected->primary_participants.end());
    const auto instance=manager.getInstance(actor.entity);
    // Layer 2 also holds the visible meshes with Receive Shadows off, which the region depth
    // pass draws again to flag their pixels (ParticipantCapture::linear_depth).
    manager.setLayerMask(instance,0xff,actor.visible?(actor.receive?1:3):0);
    manager.setCastShadows(instance,actor.physical);
    for(std::size_t i=0;i<actor.primitives;++i)manager.setMaterialInstanceAt(instance,i,actor.material);
  }
  struct CardDepth final {utils::Entity entity;double near,far;std::size_t partition_fragment;const State::Participant* participant;};
  std::vector<CardDepth> cards,transparent;
  const math::double3 forward{camera.world_from_view[2],camera.world_from_view[6],camera.world_from_view[10]};
  for(const auto& participant:state_->participants) {
    const bool visible=!selected || std::ranges::find(selected->primary_participants,participant.id)!=selected->primary_participants.end();
    // Layer 0 only: the actor loop above set layer 2 for meshes with Receive Shadows off.
    manager.setLayerMask(manager.getInstance(participant.entity),0x01,visible?1:0);
    if(visible) {
      if(participant.artwork || participant.transparent) {
        const double center=dot(math::double3(participant.center),forward);
        double extent{};for(const auto axis:participant.half_axes)extent+=std::abs(dot(math::double3(axis),forward));
        (participant.artwork || participant.partition_fragment!=no_fragment?cards:transparent).push_back({participant.entity,center-extent,center+extent,participant.partition_fragment,&participant});
      }
    }
  }
  if(cards.empty())return;
  if(cards.size()+transparent.size()>32768)throw std::runtime_error("Filament translucent blend-order capacity exceeded");
  if(!transparent.empty()) {
    // Whole-mesh alpha can be ordered with artwork only when projected bounds
    // prove separation. Center sorting cannot establish per-pixel visibility.
    auto intervals=cards;intervals.insert(intervals.end(),transparent.begin(),transparent.end());
    std::ranges::sort(intervals,[](const auto& a,const auto& b){return a.far>b.far;});
    for(std::size_t begin=0;begin<intervals.size();) {
      std::size_t end=begin+1;double near=intervals[begin].near;
      bool has_mesh=intervals[begin].participant->partition_fragment==no_fragment && !intervals[begin].participant->artwork;
      while(end<intervals.size()) {
        const double epsilon=1e-6*std::max({1.,std::abs(near),std::abs(intervals[end].far)});
        if(near>intervals[end].far+epsilon)break;
        near=std::min(near,intervals[end].near);has_mesh|=intervals[end].participant->partition_fragment==no_fragment && !intervals[end].participant->artwork;++end;
      }
      if(has_mesh && end-begin>1)throw std::runtime_error("Filament intersecting translucent mesh depth ranges require Path Tracer for this layer");
      begin=end;
    }
    std::ranges::sort(transparent,[](const auto& a,const auto& b){return a.far>b.far;});
  }
  if(state_->partition.active()) {
    const auto order=state_->partition.blend_order(camera);
    std::ranges::sort(cards,[&order](const auto& a,const auto& b){return order.at(a.partition_fragment)<order.at(b.partition_fragment);});
  } else {
  if(cards.size()>32768)throw std::runtime_error("Filament artwork card blend-order capacity exceeded");
  // Connected depth intervals form a group. Disjoint groups have an unambiguous
  // per-pixel order; an overlapping group must share a plane and use paint ties.
  // Descending far endpoints ensure no later interval can bridge a closed group.
  std::ranges::sort(cards,[](const auto& a,const auto& b){return a.far>b.far;});
  for(std::size_t begin=0;begin<cards.size();) {
    std::size_t end=begin+1;double near=cards[begin].near;
    while(end<cards.size()) {
      const double epsilon=1e-6*std::max({1.,std::abs(near),std::abs(cards[end].far)});
      if(near>cards[end].far+epsilon)break;
      near=std::min(near,cards[end].near);++end;
    }
    if(end-begin>1) {
      // Artwork uses local X/Z quads; Y thickness only pads Filament culling.
      const auto& first=*cards[begin].participant;
      auto normal=cross(math::double3(first.half_axes[2]),math::double3(first.half_axes[0]));
      const double magnitude=length(normal);bool coplanar=magnitude>0;
      if(coplanar) {
        normal/=magnitude;
        for(std::size_t i=begin;i<end;++i) {
          const auto& p=*cards[i].participant;
          const double epsilon=1e-7*std::max({1.,double(length(first.half_axes[0])),double(length(first.half_axes[2])),double(length(p.half_axes[0])),double(length(p.half_axes[2]))});
          if(std::abs(dot(math::double3(p.center)-math::double3(first.center),normal))>epsilon ||
              std::abs(dot(math::double3(p.half_axes[0]),normal))+std::abs(dot(math::double3(p.half_axes[2]),normal))>epsilon) {coplanar=false;break;}
        }
      }
      if(!coplanar)throw std::runtime_error("Filament artwork cards with intersecting camera-depth ranges require Path Tracer for this layer");
      std::stable_sort(cards.begin()+static_cast<std::ptrdiff_t>(begin),cards.begin()+static_cast<std::ptrdiff_t>(end),
          [](const auto& a,const auto& b){return a.participant->paint_tie<b.participant->paint_tie;});
    }
    begin=end;
  }
  }
  if(!transparent.empty()) {
    // BSP traversal orders overlapping rays, not spatially disjoint cards' depth
    // intervals. Put cards in mesh-separated bands without disturbing BSP order
    // within a band; admission above proves every mesh/card pair is disjoint.
    const auto band=[&](const CardDepth& card) {
      return std::lower_bound(transparent.begin(),transparent.end(),card.far,
          [](const CardDepth& mesh,double depth){return mesh.near>depth;})-transparent.begin();
    };
    std::stable_sort(cards.begin(),cards.end(),[&](const auto& a,const auto& b){return band(a)<band(b);});
    std::vector<CardDepth> ordered;ordered.reserve(cards.size()+transparent.size());
    std::size_t next{};
    for(const auto& card:cards) {
      while(next<transparent.size() && transparent[next].near>card.far)ordered.push_back(transparent[next++]);
      ordered.push_back(card);
    }
    while(next<transparent.size())ordered.push_back(transparent[next++]);
    cards=std::move(ordered);
  }
  for(std::size_t i=0;i<cards.size();++i) {
    const auto instance=manager.getInstance(cards[i].entity);
    manager.setGlobalBlendOrderEnabledAt(instance,cards[i].participant->primitive,true);
    manager.setBlendOrderAt(instance,cards[i].participant->primitive,static_cast<std::uint16_t>(i));
  }
}
void LayerScene::update(const solid::Scene& input,const std::filesystem::path& packages,bool rebuild_materials,bool rebuild_environment) {
  using namespace filament;auto& s=*state_;auto& engine=s.engine;auto& scene=s.scene;
  const auto update_begin=std::chrono::steady_clock::now();double mesh_cpu_ms{},actor_cpu_ms{};
  s.clear();
  s.graph_materials.clear();
  if(s.field_projection_changed && !rebuild_materials)s.clear_depth();
  s.field_projection_changed=false;
  const auto to709=color::rgb_transform(color::rendering_rgb_space(input.rendering_space),color::LinearRgbSpace::rec709);
  if(rebuild_materials) {
  s.clear_depth();s.descriptors={};s.program_textures.clear();
   ++s.texture_generation;
   std::vector<std::string> texture_keys;
   for(const auto& texture:input.textures) {
     auto found=std::ranges::find(s.texture_holds,texture,&State::HeldTexture::texture);
     if(found==s.texture_holds.end()) {
       s.texture_holds.push_back({texture,s.next_texture_identity++,s.texture_generation});
       found=s.texture_holds.end()-1;
     }
     found->seen=s.texture_generation;
     texture_keys.push_back((texture->artwork_mode?"artwork:":"")+std::to_string(found->identity));
   }
  for(const auto& m:input.materials) {
    core::GltfMaterial out;const auto c=m.gltf?m.source_color:solid::convert_rgb(m.color,to709),e=m.gltf?m.source_emission:solid::convert_rgb(m.emission,to709);
    out.base_color={c.x,c.y,c.z,m.opacity};out.emissive={e.x,e.y,e.z};out.metallic=m.metalness;out.roughness=m.roughness;
    out.double_sided=m.double_sided;out.unlit=m.unlit;out.alpha=static_cast<core::GltfAlpha>(m.gltf?m.alpha_mode:m.opacity<1?2:0);out.alpha_cutoff=m.alpha_cutoff;
    out.base_map=binding(m.base_map,s.descriptors);out.metal_rough_map=binding(m.metal_rough_map,s.descriptors);out.normal_map=binding(m.normal_map,s.descriptors);
    out.emissive_map=binding(m.emissive_map,s.descriptors);out.occlusion_map=binding(m.occlusion_map,s.descriptors);
    if(m.canvas_texture!=~0u){out.unlit=true;out.double_sided=true;out.alpha=core::GltfAlpha::blend;out.base_color={m.opacity,m.opacity,m.opacity,m.opacity};
      out.base_map.texture=s.descriptors.textures.size();s.descriptors.textures.push_back({m.canvas_texture,9729,9729,33071,33071});}
    s.descriptors.materials.push_back(out);
    auto& slots=s.program_textures.emplace_back();
    for(std::uint32_t slot=0;slot<m.program_map_count && m.program_maps+slot<input.shader_maps.size();++slot)
      slots.push_back({binding(input.shader_maps[m.program_maps+slot],s.descriptors),true});
  }
  if(!s.materials)s.materials=std::make_unique<Materials>(engine,s.descriptors,packages);
   s.materials->texture_keys(std::move(texture_keys));
   s.materials->texture_callbacks([textures=input.textures](std::size_t index,bool) {
    const auto& texture=*textures.at(index);image_io::TexturePixels pixels;pixels.size={texture.width,texture.height};
    const auto count=std::size_t(texture.width)*texture.height;pixels.rgba.resize(count);
    if(texture.artwork_mode && texture.pixels.size()>=count){for(std::size_t i=0;i<count;++i){const auto p=texture.pixels[i];pixels.rgba[i]={p.r,p.g,p.b,p.a};}return pixels;}
     if(texture.source_pixels.size()<count)throw std::runtime_error("Filament layer requires source-linear material texture pixels");
    for(std::size_t i=0;i<count;++i){const auto p=texture.source_pixels[i];pixels.rgba[i]={glm::unpackHalf1x16(p.r),glm::unpackHalf1x16(p.g),glm::unpackHalf1x16(p.b),glm::unpackHalf1x16(p.a)};}return pixels;
  },[textures=input.textures,&engine,&s,packages](std::size_t index,bool)->Texture* {
    const auto& texture=*textures.at(index);if(!texture.external)return nullptr;
    const auto import_start=std::chrono::steady_clock::now();
    auto* result=import_artwork_texture(s.platform,engine,texture.external,texture.width,texture.height);
    if(vecto::platform::environment_set("VECTO_ARTWORK_CAPTURE_TRACE"))std::fprintf(stderr,"Artwork Filament import width=%u height=%u elapsed_ms=%.3f\n",
        texture.width,texture.height,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-import_start).count());
    return texture.artwork_mode ? convert_artwork(engine,result,texture.artwork_mode,packages) : result;
  });
  }
   s.materials->field_provider([textures=input.textures,&engine,&s](const auto& map)->Texture* {
     for(const auto& texture:textures)if(texture->field_source==map && texture->external)
       return import_raw_field(s.platform,engine,texture->external);
     return nullptr;
   });
   if(rebuild_materials)s.materials->begin_update();
  s.groups.resize(s.partition.groups().size());
  std::vector<std::size_t> instance_groups(input.instances.size(),no_fragment);
  for(std::size_t i=0;i<s.groups.size();++i) {
    auto& held=s.groups[i];const auto& group=s.partition.groups()[i];const auto source=group.primitive;
    instance_groups[group.instance]=i;
    if(source->indices.empty()){held={};continue;}
    const auto& material=input.materials.at(input.instances[group.instance].material);
    const auto normal_uv=tangent_uv(input,material);
    if(held.source!=source || held.normal_uv!=normal_uv) {
      if(!held.geometry || !held.geometry->update(*source,normal_uv))held.geometry=std::make_unique<Geometry>(engine,*source,normal_uv);
      held.source=source;held.box=bounds(source->bounds);held.normal_uv=normal_uv;
    }
  }
  auto previous=std::move(s.geometry);s.geometry.clear();
  auto previous_wire=std::move(s.wire_geometry);
  s.wire_geometry.clear();
  s.displaced.clear();
  s.displaced_groups.clear();
  for(std::size_t instance_index=0;instance_index<input.instances.size();++instance_index) {
    const auto& instance=input.instances[instance_index];
    // The canvas applies catcher shadows from catcher-space maps (LayerSession::render).
    if(!(instance.visibility_mask&solid::kVisibilityBoth) || instance.light_index!=~0u || instance.shadow_catcher)continue;
    const auto& material=input.materials.at(instance.material);
    if(material.holdout && material.canvas_texture==~0u)throw std::runtime_error("Filament layer artwork/catcher composition is unavailable");
    // Without a normal map only the shading normal matters; an absent UV set
    // selects normal-only tangent frames instead of per-pose UV tangent solving.
    const bool artwork=material.canvas_texture!=~0u;
    auto normal_uv=tangent_uv(input,material);
    // Disabling a map does not invalidate the mesh's existing tangent frame.
    if(normal_uv==2)
      for(const auto& [held_key,held]:previous)if(held_key.first==instance.mesh && held.source==input.meshes.at(instance.mesh)){normal_uv=held_key.second;break;}
    const auto key=std::pair{instance.mesh,normal_uv};
    const auto group_index=instance_groups[instance_index];
    const auto mesh_begin=std::chrono::steady_clock::now();
    if(group_index==no_fragment && !s.geometry.contains(key)) {
      const auto& source=input.meshes.at(instance.mesh);auto old=previous.extract(key);State::Mesh entry;
      if(old && old.mapped().source==source)entry=std::move(old.mapped());
      else {
        auto data=primitive(*source);if(artwork){data.uv_sets=1;for(auto& v:data.vertices)v.uv[0]={(v.position[0]+1)*.5f,(v.position[2]+1)*.5f};}entry.source=source;entry.box=bounds(data.bounds);
        if(old && old.mapped().geometry->update(data,key.second))entry.geometry=std::move(old.mapped().geometry);
        else entry.geometry=std::make_unique<Geometry>(engine,data,key.second);
      }
      s.geometry.emplace(key,std::move(entry));
    }
    // A Material reading Wireframe draws the mesh's corner copy (wire_primitive). Card fragments
    // and artwork planes keep their shared geometry, which reads no edges.
    const bool wired=!artwork && group_index==no_fragment && solid::program_reads_wireframe(input.shader_words,material);
    if(wired && !s.wire_geometry.contains(key)) {
      const auto& source=input.meshes.at(instance.mesh);
      auto old=previous_wire.extract(key);
      State::Mesh entry;
      if(old && old.mapped().source==source) {
        entry=std::move(old.mapped());
      } else {
        // A posed copy of the same mesh keeps its corners: only the vertex data changes.
        const bool same_topology=old && old.mapped().source && old.mapped().source->triangles==source->triangles &&
                                 old.mapped().source->hidden_edges==source->hidden_edges;
        std::vector<WireCorner> corners;
        const auto data=wire_primitive(primitive(*source),same_topology?std::vector<std::uint8_t>{}:solid::wire_hidden_edges(*source),corners);
        entry.source=source;
        entry.box=bounds(data.bounds);
        if(same_topology && old.mapped().geometry->update(data,key.second)) {
          entry.geometry=std::move(old.mapped().geometry);
        } else {
          // The corners above skipped the hidden edges a reused buffer would have kept.
          if(same_topology)(void)wire_primitive(data,solid::wire_hidden_edges(*source),corners);
          entry.geometry=std::make_unique<Geometry>(engine,data,key.second,std::vector<DisplacementSteps>{},std::move(corners));
        }
      }
      s.wire_geometry.emplace(key,std::move(entry));
    }
    mesh_cpu_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-mesh_begin).count();
    const auto actor_begin=std::chrono::steady_clock::now();
    // `diced_offsets`: a diced group's triangle ranges per base triangle, for its fragments.
    const auto append=[&](const Geometry& mesh,const Box& box,const CardPartition::Group* group,bool diced_mesh,
                          const std::vector<std::uint32_t>* diced_offsets=nullptr) {
      if(vecto::platform::environment_set("VECTO_FILAMENT_LAYER_DIAGNOSTIC")) {
        std::fprintf(stderr,"Filament geometry vertices=%zu triangles=%zu alpha_mode=%u opacity=%f fragments=%zu\n",input.meshes.at(instance.mesh)->vertices.size(),mesh.triangle_indices()/3,material.alpha_mode,material.opacity,group?group->fragments.size():1);
      }
      auto entity=utils::EntityManager::get().create();s.entities.push_back(entity);
      const auto count=group?group->fragments.size():1;
      const auto identity=std::to_string(instance.source_id)+":"+std::to_string(material.surface_identity[0])+":"+std::to_string(material.surface_identity[1]);
      const auto& fixed=s.descriptors.materials.at(instance.material);
      MaterialInstance* physical{};
      // A constant Coat has no fixed package: it runs the interpreter packages without a program
      // (not a material with texture maps, which only the fixed package samples).
      const auto mapped=[](const core::GltfTextureBinding& binding) { return binding.texture || binding.image; };
      const bool constant_coat=material.coat>0 && !artwork && !mapped(fixed.base_map) && !mapped(fixed.normal_map) &&
          !mapped(fixed.emissive_map) && !mapped(fixed.occlusion_map) && !mapped(fixed.metal_rough_map);
      if(auto program=layer_program(input,material);program || constant_coat) {
        // A Material graph: its constants and settings, program, texture table and the tag's
        // Mapping on the UV inputs, with the tag's Field mapping when it has one.
        core::ResolvedSurfaceMaterial resolved;
        resolved.surface.coat=material.coat;
        resolved.surface.base_color=fixed.base_color;resolved.surface.emissive=fixed.emissive;
        resolved.surface.metallic=fixed.metallic;resolved.surface.roughness=fixed.roughness;
        resolved.surface.alpha_cutoff=fixed.alpha_cutoff;resolved.surface.double_sided=fixed.double_sided;
        resolved.surface.unlit=fixed.unlit;resolved.surface.alpha=fixed.alpha;
        // Displacement (SG-007); the solid Material holds its scale in World units.
        resolved.surface.displacement_scale=material.displacement_scale/solid::kWorldUnitsPerPixel;
        resolved.surface.displacement_midlevel=material.displacement_midlevel;
        resolved.program.program=std::move(program);
        if(instance.material<s.program_textures.size())resolved.program_textures=s.program_textures[instance.material];
        const auto& mapping=material.program_mapping;
        resolved.mapping.uv=material.program_uv_set==~0u?-1:int(material.program_uv_set);
        resolved.mapping.scale={mapping.tag_scale[0],mapping.tag_scale[1]};
        resolved.mapping.offset={mapping.tag_offset[0],mapping.tag_offset[1]};
        resolved.mapping.rotation=mapping.tag_rotation;
        if(mapping.field_texture!=~0u)for(const auto& fields:input.mapping_fields)if(fields.tag==material.surface_identity[1]) {
          resolved.field_map=fields.map;
          resolved.document_from_film=core::compose(fields.document_from_artboard,s.artboard_from_film);
          resolved.document_from_artboard=fields.document_from_artboard;
          resolved.field_artboard_from_film=s.artboard_from_film;
          resolved.field_lens=s.field_lens;
          break;
        }
        physical=s.materials->get(resolved,identity,false,true,artwork,diced_mesh);
        // Texture Coordinate (5.3): this mesh's Generated box and the layer's camera.
        auto& generated=s.graph_materials[physical];
        std::copy(std::begin(material.program_generated),std::end(material.program_generated),generated.begin());
        std::copy(std::begin(material.program_object),std::end(material.program_object),generated.begin()+6);
        Materials::coordinates(*physical,generated.data(),&s.shader_camera);
        // Object Info Location and Clone Info: the instance's origin in document pixels (as the
        // path tracer's program_point) and its Cloner member.
        const auto& placement=instance.world_from_local.values;
        const float origin[3]{placement[3]*100.f,-placement[7]*100.f,-placement[11]*100.f};
        Materials::object(*physical,origin,material.program_clone);
      } else physical=s.materials->get(fixed,identity,false,true,artwork);
      const bool transparent=material.gltf?material.alpha_mode==2:material.opacity<1;
      s.actors.push_back({entity,instance.participant,physical,count,artwork,material.gltf,transparent,bool(instance.visibility_mask&solid::kVisibilityCamera),bool(instance.visibility_mask&solid::kVisibilityPhysical),true,instance.receive_shadows});
      RenderableManager::Builder builder(count);
      // Displaced vertices leave the base mesh's box: the vertex stage moves them.
      if(diced_mesh)builder.culling(false);
      builder.boundingBox(box).castShadows((instance.visibility_mask&solid::kVisibilityPhysical)!=0 && !(instance.hidden_rays&solid::kHiddenShadow)).receiveShadows(!artwork && instance.receive_shadows);
      for(std::size_t i=0;i<count;++i) {
        if(group) {
          const auto& fragment=s.partition.fragments()[group->fragments[i]];
          std::size_t index_offset=fragment.offset,index_count=fragment.count;
          if(diced_offsets) {
            const auto& offsets=*diced_offsets;
            const auto first=std::min<std::size_t>(fragment.offset/3,offsets.size()-1);
            const auto last=std::min<std::size_t>((fragment.offset+fragment.count)/3,offsets.size()-1);
            index_offset=std::size_t(offsets[first])*3;
            index_count=std::size_t(offsets[last]-offsets[first])*3;
          }
          builder.geometry(i,RenderableManager::PrimitiveType::TRIANGLES,mesh.vertices(),mesh.triangles(),index_offset,index_count);
        } else builder.geometry(i,RenderableManager::PrimitiveType::TRIANGLES,mesh.vertices(),mesh.triangles());
        builder.material(i,physical);
      }
      if(builder.build(engine,entity)!=RenderableManager::Builder::Success)throw std::runtime_error("Cannot create native Filament mesh instance");
      math::mat4 transform;for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col)transform[col][row]=instance.world_from_local.values[row*4+col];
      for(std::size_t i=0;i<count;++i) {
        auto fragment_box=box;std::size_t fragment_index=no_fragment;
        if(group) {
          fragment_index=group->fragments[i];const auto& fragment=s.partition.fragments()[fragment_index];
          for(unsigned axis=0;axis<3;++axis) {
            fragment_box.center[axis]=(fragment.minimum[axis]+fragment.maximum[axis])*.5f;
            fragment_box.halfExtent[axis]=std::max(.001f,(fragment.maximum[axis]-fragment.minimum[axis])*.5f);
          }
        }
        const auto center=transform*math::float4(fragment_box.center,1);
        std::array<math::float3,3> axes;for(unsigned axis=0;axis<3;++axis)axes[axis]=math::float3(transform[axis].xyz)*fragment_box.halfExtent[axis];
        if(instance.visibility_mask&solid::kVisibilityCamera)s.participants.push_back({entity,instance.participant,artwork,transparent,math::float3(center.xyz),axes,fragment_index,i,instance.paint_tie});
      }
      engine.getTransformManager().create(entity,{},transform);scene.addEntity(entity);
    };
    if(group_index!=no_fragment) {
      const auto& held=s.groups[group_index];
      const auto& group=s.partition.groups()[group_index];
      // A translucent displacing mesh draws its group's dicing, fragment by fragment.
      if(held.geometry && !artwork && layer_displaces(input,material)) {
        s.displaced_groups.push_back(group_index);
        const auto diced=s.diced_groups.find(group_index);
        if(diced!=s.diced_groups.end() && diced->second.group_source==group.primitive) {
          append(*diced->second.geometry,held.box,&group,true,&diced->second.triangle_offsets);
        } else append(*held.geometry,held.box,&group,false);
      } else if(held.geometry)append(*held.geometry,held.box,&group,false);
    } else {
      const auto& held=s.geometry.at(key);
      // A displacing Material draws the diced mesh once LayerScene::dice has one.
      const bool displaces=!artwork && layer_displaces(input,material);
      if(displaces)s.displaced.push_back({key,instance_index});
      // A deformed mesh draws undiced until its redice: the old dicing has the old shape.
      auto diced=displaces?s.diced.find(key):s.diced.end();
      if(diced!=s.diced.end() && diced->second.source!=input.meshes.at(instance.mesh))diced=s.diced.end();
      if(diced!=s.diced.end())append(*diced->second.geometry,held.box,nullptr,true);
      else if(wired)append(*s.wire_geometry.at(key).geometry,held.box,nullptr,false);
      else append(*held.geometry,held.box,nullptr,false);
    }
    actor_cpu_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-actor_begin).count();
  }
  // Diced meshes no displacing instance draws any more (the entities were just rebuilt).
  s.retired_diced.clear();
  std::erase_if(s.diced,[&](const auto& entry) {
    return std::ranges::none_of(s.displaced,[&](const auto& item){return item.first==entry.first;});
  });
  std::erase_if(s.diced_groups,[&](const auto& entry) {
    return std::ranges::find(s.displaced_groups,entry.first)==s.displaced_groups.end() ||
        entry.second.group_source!=s.partition.groups()[entry.first].primitive;
  });
  if(rebuild_materials) {
    s.materials->end_update();
    std::erase_if(s.texture_holds,[&](const auto& held){return held.seen+(held.texture->artwork_mode?0u:1u)<s.texture_generation;});
  }
  if(vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE"))std::fprintf(stderr,"Filament scene mesh_ms=%.3f actors_ms=%.3f through_actors_ms=%.3f\n",mesh_cpu_ms,actor_cpu_ms,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-update_begin).count());
  for(const auto& light:input.lights) {
    if(light.instance>=input.instances.size())continue;
    const auto& material=input.materials.at(input.instances[light.instance].material);auto emission=solid::convert_rgb(material.emission,to709);
    const float peak=std::max({emission.x,emission.y,emission.z});if(peak<=0)continue;
    auto entity=utils::EntityManager::get().create();s.entities.push_back(entity);
    // Raster approximation: the sampled native emitter becomes a finite-cone light
    // at the same center, direction and integrated flux; no reference-local lamps.
    if(LightManager::Builder(LightManager::Type::SPOT).position(vector(light.center)).direction(vector(light.normal))
      .color(vector(emission)/peak).intensity(peak*light.area*std::numbers::pi_v<float>)
      .spotLightCone(std::acos(std::clamp(light.spread_cosine,-1.f,1.f))*.8f,std::min(1.56f,std::acos(std::clamp(light.spread_cosine,-1.f,1.f))))
      .falloff(10000).castShadows(true).build(engine,entity)!=LightManager::Builder::Success)throw std::runtime_error("Cannot create native Filament light");
    scene.addEntity(entity);
  }
  if(rebuild_environment) {
    if (!s.environment) s.environment = std::make_unique<LayerEnvironment>(engine, scene);
    s.environment->update(input);
  }
}
std::size_t LayerScene::retained_texture_bytes(const solid::Scene& next) const {
  std::size_t bytes=state_->materials?state_->materials->field_texture_bytes():0;
  for(const auto& texture:state_->texture_holds)
    if(std::find(next.textures.begin(),next.textures.end(),texture.texture)==next.textures.end())
      bytes+=std::size_t(texture.texture->width)*texture.texture->height*32;
  return bytes;
}
std::size_t LayerScene::material_instance_count() const {return state_->materials->instance_count();}
std::size_t LayerScene::material_texture_count() const {return state_->materials->texture_count();}
const void* LayerScene::mesh_identity(std::uint32_t mesh) const {
  for(const auto& [key,value]:state_->geometry)if(key.first==mesh)return value.geometry.get();
  return nullptr;
}
filament::MaterialInstance* LayerScene::participant_material(std::uint32_t participant) const {
  for(const auto& actor:state_->actors)if(actor.id==participant)return actor.material;
  return nullptr;
}
LayerScene::~LayerScene()=default;
bool LayerScene::dice(const filament::Camera& camera,unsigned width,unsigned height,const solid::Scene& input,
                      const core::ResourceBudget& budget) {
  auto& s=*state_;
  DicingBatch batch;
  const auto clip=camera.getCullingProjectionMatrix()*camera.getViewMatrix();
  for(int column=0;column<4;++column)
    for(int row=0;row<4;++row)batch.camera.clip_from_world[std::size_t(column*4+row)]=float(clip[column][row]);
  const auto position=camera.getPosition();
  batch.camera.position={float(position.x),float(position.y),float(position.z)};
  batch.camera.width=std::max(1u,width);
  batch.camera.height=std::max(1u,height);
  batch.camera.orthographic=camera.getCullingProjectionMatrix()[2][3]==0.0;
  const float rate=std::clamp(std::isfinite(input.dicing_rate)?input.dicing_rate:1.f,.5f,64.f);
  // One request per mesh key; its instances share the dicing at the finest one's factors.
  std::vector<std::pair<std::uint32_t,unsigned>> keys;
  for(const auto& [key,index]:s.displaced)if(std::ranges::find(keys,key)==keys.end())keys.push_back(key);
  std::erase_if(s.dicing_sources,[&](const auto& entry){return std::ranges::find(keys,entry.first)==keys.end();});
  const auto& groups=s.displaced_groups;
  DicingKey hash;
  hash << batch.camera.clip_from_world << batch.camera.width << batch.camera.height << rate << keys.size() << groups.size();
  const auto share=budget.usage().limit/4/std::max<std::size_t>(1,keys.size()+groups.size());
  const auto columns_of=[](const auto& instance) {
    // Solid transforms are three rows of four; the plan wants column-major 4x4.
    const auto& m=instance.world_from_local.values;
    std::array<float,16> columns{};
    for(std::size_t column=0;column<4;++column)
      for(std::size_t row=0;row<3;++row)columns[column*4+row]=m[row*4+column];
    columns[15]=1;
    return columns;
  };
  for(const auto& key:keys) {
    const auto& mesh=input.meshes.at(key.first);
    auto& source=s.dicing_sources[key];
    if(source.mesh!=mesh)source={mesh,std::make_shared<const core::GltfPrimitive>(primitive(*mesh))};
    DicingRequest request;
    request.primitive=source.primitive;
    request.rate=rate*kFilamentDicingScale;
    request.byte_budget=share;
    for(const auto& [instance_key,index]:s.displaced) {
      if(instance_key!=key)continue;
      const auto columns=columns_of(input.instances[index]);
      request.world_from_local.push_back(columns);
      hash << columns;
    }
    hash << key << reinterpret_cast<std::uintptr_t>(mesh.get());
    batch.meshes.push_back(std::move(request));
  }
  // Card partition groups follow the mesh keys; each belongs to one instance.
  for(const auto group_index:groups) {
    const auto& group=s.partition.groups()[group_index];
    DicingRequest request;
    request.primitive=group.primitive;
    request.rate=rate*kFilamentDicingScale;
    request.byte_budget=share;
    const auto columns=columns_of(input.instances[group.instance]);
    request.world_from_local.push_back(columns);
    hash << columns << group_index << reinterpret_cast<std::uintptr_t>(group.primitive.get());
    batch.meshes.push_back(std::move(request));
  }
  batch.key=hash.value;
  // Swaps a finished dicing in; the caller rebuilds the entities to draw it.
  const auto apply=[&](DicedBatch result) {
    float limited=0;
    for(std::size_t k=0;k<keys.size() && k<result.meshes.size();++k) {
      auto& mesh=result.meshes[k];
      // The entities still draw the previous dicing until the caller rebuilds them.
      if(const auto old=s.diced.find(keys[k]);old!=s.diced.end()) {
        s.retired_diced.push_back(std::move(old->second.geometry));
        s.diced.erase(old);
      }
      if(!mesh.fits || mesh.primitive.indices.empty())continue;
      if(mesh.limited_by_memory)limited=std::max(limited,mesh.effective_rate/kFilamentDicingScale);
      State::DicedMesh entry;
      try {entry.charge=budget.reserve(mesh.bytes,"diced displacement geometry");}
      catch(const std::exception&) {limited=std::max(limited,mesh.effective_rate/kFilamentDicingScale);continue;}
      entry.geometry=std::make_unique<Geometry>(s.engine,mesh.primitive,keys[k].second,std::move(mesh.steps));
      entry.source=input.meshes.at(keys[k].first);
      s.diced[keys[k]]=std::move(entry);
    }
    for(std::size_t g=0;g<groups.size() && keys.size()+g<result.meshes.size();++g) {
      auto& mesh=result.meshes[keys.size()+g];
      const auto group_index=groups[g];
      if(const auto old=s.diced_groups.find(group_index);old!=s.diced_groups.end()) {
        s.retired_diced.push_back(std::move(old->second.geometry));
        s.diced_groups.erase(old);
      }
      if(!mesh.fits || mesh.primitive.indices.empty())continue;
      if(mesh.limited_by_memory)limited=std::max(limited,mesh.effective_rate/kFilamentDicingScale);
      State::DicedMesh entry;
      try {entry.charge=budget.reserve(mesh.bytes,"diced displacement geometry");}
      catch(const std::exception&) {limited=std::max(limited,mesh.effective_rate/kFilamentDicingScale);continue;}
      entry.geometry=std::make_unique<Geometry>(s.engine,mesh.primitive,s.groups[group_index].normal_uv,std::move(mesh.steps));
      entry.group_source=s.partition.groups()[group_index].primitive;
      entry.triangle_offsets=std::move(mesh.triangle_offsets);
      s.diced_groups[group_index]=std::move(entry);
    }
    if(limited>0) {
      char text[96];
      std::snprintf(text,sizeof text,"Displacement detail limited by memory: %.1f px",double(limited));
      s.notice=text;
    } else s.notice.clear();
  };
  if(batch.key==s.dicing_key) {
    auto result=s.dicer->take();
    if(!result || result->key!=s.dicing_key)return false;
    apply(std::move(*result));
    return true;
  }
  s.dicing_key=batch.key;
  if((keys.empty() && groups.empty()) || !dicing_available()) {
    // No entity draws a diced mesh without a displacing instance.
    s.dicer->cancel();
    s.notice.clear();
    return false;
  }
  const bool shown=!s.diced.empty() || !s.diced_groups.empty();
  s.dicer->submit(std::move(batch),!shown);
  return false;
}
void LayerScene::geometry_ready(std::function<void()> ready) {state_->dicer->ready(std::move(ready));}
bool LayerScene::dicing_pending() const {return state_->dicer->busy();}
std::string LayerScene::dicing_notice() const {return state_->notice;}
}
