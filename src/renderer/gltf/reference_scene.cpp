#include "reference_scene.hpp"
#include "vecto/core/material_field_map.hpp"
#include "vecto/core/image_intent.hpp"
#include "geometry.hpp"
#include "dicing_scheduler.hpp"
#include "materials.hpp"
#include "vecto/image_io/texture_pixels.hpp"
#include "vecto/core/shader_program.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "solid/geometry/mesh_wire_edges.hpp"
#include <filament/Engine.h>
#include <filament/Scene.h>
#include <filament/Camera.h>
#include <filament/RenderableManager.h>
#include <filament/TransformManager.h>
#include <filament/LightManager.h>
#include <filament/MaterialInstance.h>
#include <math/mat4.h>
#include <utils/EntityManager.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <map>
#include <set>
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <array>
#include <utility>
namespace vecto::renderer::gltf {
namespace {
using namespace filament;
void require(bool value,const char* message) { if (!value) throw std::runtime_error(message); }
math::mat4 matrix(const core::GltfMatrix& value) {
  math::mat4 result;
  for (unsigned row=0;row<4;++row) for (unsigned column=0;column<4;++column) result[column][row]=value[row*4+column];
  return result;
}
Box box(const core::GltfBounds& bounds) {
  math::float3 center{},half{.001f,.001f,.001f};
  if (bounds.valid) for (unsigned axis=0;axis<3;++axis) {
    center[axis]=float((bounds.minimum[axis]+bounds.maximum[axis])/2);
    half[axis]=std::max(.001f,float((bounds.maximum[axis]-bounds.minimum[axis])/2));
    require(std::isfinite(center[axis]) && std::isfinite(half[axis]),"glTF bounds exceed GPU precision");
  }
  return {center,half};
}
std::size_t reservation(const core::GltfSource& source) {
  require(source.triangles<=1000000 && source.vertices<=1000000 && source.materials.size()<=128,"glTF renderer scene limit exceeded");
  std::size_t bytes=64ULL<<20,maximum=0;
  for (const auto& mesh:source.meshes) for (const auto& primitive:mesh.primitives) {
    maximum=std::max(maximum,primitive.vertices.size());
    bytes+=primitive.vertices.size()*384+primitive.indices.size()*24;
    bytes+=((primitive.vertices.size()+1023)/1024)*1024*primitive.morphs.size()*32;
  }
  bytes+=maximum*256+source.materials.size()*(1ULL<<20);
  // Every image a texture of the file names: its Materials' graphs read them (shader-graph.md
  // 4.6); document images and other sources are charged as Materials bind them.
  std::set<std::size_t> used;
  for (const auto& texture:source.textures) used.insert(texture.image);
  std::uint64_t pixels=0;
  for (const auto index:used) {
    const auto size=image_io::inspect_texture(source.images.at(index).encoded);
    require(size.width<=8192 && size.height<=8192,"glTF material texture exceeds 8192 pixels");
    const auto count=std::uint64_t(size.width)*size.height; pixels+=count;
    require(pixels<=64ULL*1024*1024,"glTF decoded material pixel limit exceeded");
    // Float upload plus F16 full mip chain, alignment and row staging. The fixed
    // engine/driver estimate belongs to the outer admission ledger, not this sum.
    bytes+=std::size_t(count)*32+std::size_t(size.width)*32;
  }
  return bytes;
}
core::GltfPrimitive floor_primitive() {
  core::GltfPrimitive out; out.vertices.resize(4); out.indices={0,2,1,0,3,2}; out.uv_sets=1;
  const std::array<math::float3,4> positions{{{-4,0,-4},{4,0,-4},{4,0,4},{-4,0,4}}};
  for (unsigned i=0;i<4;++i) {
    auto& vertex=out.vertices[i]; vertex.position={positions[i].x,positions[i].y,positions[i].z}; vertex.normal={0,1,0};
    vertex.uv[0]={float(i==1 || i==2),float(i>=2)};
  }
  return out;
}
}
struct ReferenceScene::State final {
  filament::Engine& engine;
  filament::Scene& scene;
  std::shared_ptr<const core::GltfSource> source;
  std::shared_ptr<core::ResourceBudget::Lease> charge;
  core::ResourceBudget budget;
  using TextureCharges=std::map<std::pair<std::string,bool>,core::ResourceBudget::Lease>;
  std::shared_ptr<TextureCharges> texture_charges=std::make_shared<TextureCharges>();
  std::map<TextureCharges::key_type,std::size_t> texture_charge_seen;
  std::size_t texture_generation{};
  std::unique_ptr<Materials> materials;
  std::vector<std::vector<std::unique_ptr<Geometry>>> meshes;
  struct Renderable { std::size_t node,primitive; utils::Entity entity; };
  std::vector<Renderable> renderables;
  std::vector<utils::Entity> lights;
  std::vector<std::vector<core::ResolvedSurfaceMaterial>> resolved;
  std::vector<Materials::LiveArtwork> live;
  bool live_changed{};
  std::unique_ptr<Geometry> floor;
  filament::MaterialInstance* floor_material{};
  utils::Entity floor_entity;
  std::optional<std::size_t> camera;
  Display mode{Display::shaded};
  std::optional<core::GltfReferenceIntent> settings;
  double evaluation{};
  // Displacement (SG-007): per renderable, its diced mesh (null: draws the base mesh) and the
  // budget charge for it; the batch key last requested and the scheduler that dices it.
  std::vector<std::unique_ptr<Geometry>> diced;
  std::vector<core::ResourceBudget::Lease> diced_charges;
  std::unique_ptr<DicingScheduler> dicer=std::make_unique<DicingScheduler>();
  std::uint64_t dicing_key{};
  float dicing_rate{1};
  unsigned film_width{1},film_height{1};
  bool dicing_synchronous{};
  std::string notice;
  // Wireframe (shader-graph.md 5.3): per renderable, its corner copy once a Material reading
  // Wireframe shades it, and the budget charge for it.
  std::vector<std::unique_ptr<Geometry>> wires;
  std::vector<core::ResourceBudget::Lease> wire_charges;
  bool reads_wireframe(std::size_t renderable) const {
    const auto& r=renderables[renderable];
    if(r.node>=resolved.size() || r.primitive>=resolved[r.node].size())return false;
    const auto& program=resolved[r.node][r.primitive].program.program;
    return program && (program->inputs_mask&(1u<<SG_INPUT_WIREFRAME))!=0u;
  }
  const Geometry* wire_geometry(std::size_t renderable);
  bool displaces(std::size_t renderable) const {
    const auto& r=renderables[renderable];
    if(r.node>=resolved.size() || r.primitive>=resolved[r.node].size())return false;
    const auto& program=resolved[r.node][r.primitive].program.program;
    return program && program->displaces;
  }
  void update_dicing(const filament::Camera&,const core::GltfPose&);
  void apply_dicing(DicedBatch,const std::vector<std::size_t>& targets);
  void rebind();
  void rebuild(std::size_t renderable,const Geometry&);
  State(filament::Engine& e,filament::Scene& s,std::shared_ptr<const core::GltfSource> input,const core::ResourceBudget& b):engine(e),scene(s),source(std::move(input)),budget(b) {}
  ~State() {
    dicer.reset();
    for (const auto& r:renderables) {scene.remove(r.entity); engine.destroy(r.entity); utils::EntityManager::get().destroy(r.entity);}
    for (const auto e:lights) {scene.remove(e); engine.destroy(e); utils::EntityManager::get().destroy(e);}
    if (floor_entity) {scene.remove(floor_entity); engine.destroy(floor_entity); utils::EntityManager::get().destroy(floor_entity);}
    if (floor_material) engine.destroy(floor_material);
  }
};
namespace {
// FNV-1a over the bytes of trivially copyable values.
struct KeyHash final {
  std::uint64_t value{1469598103934665603ull};
  template<class T> KeyHash& operator<<(const T& item) {
    unsigned char bytes[sizeof(T)];
    std::memcpy(bytes,&item,sizeof(T));
    for(const auto byte:bytes)value=(value^byte)*1099511628211ull;
    return *this;
  }
};
std::array<float,16> columns(const filament::math::mat4& m) {
  std::array<float,16> result{};
  for(int column=0;column<4;++column)for(int row=0;row<4;++row)result[std::size_t(column*4+row)]=float(m[column][row]);
  return result;
}
std::array<float,16> columns(const core::GltfMatrix& rows) {
  std::array<float,16> result{};
  for(std::size_t column=0;column<4;++column)for(std::size_t row=0;row<4;++row)result[column*4+row]=float(rows[row*4+column]);
  return result;
}
}
// Requests the diced meshes this camera needs (SG-007): the same key keeps what is shown or
// queued; a new one is diced once the view settles, or now when nothing diced is shown yet.
void ReferenceScene::State::update_dicing(const filament::Camera& camera,const core::GltfPose& pose) {
  DicingBatch batch;
  batch.camera.clip_from_world=columns(camera.getCullingProjectionMatrix()*camera.getViewMatrix());
  const auto position=camera.getPosition();
  batch.camera.position={float(position.x),float(position.y),float(position.z)};
  batch.camera.width=film_width;
  batch.camera.height=film_height;
  batch.camera.orthographic=camera.getCullingProjectionMatrix()[2][3]==0.0;
  std::vector<std::size_t> targets;
  for(std::size_t i=0;i<renderables.size();++i) {
    const auto& r=renderables[i];
    if(displaces(i) && scene.hasEntity(r.entity))targets.push_back(i);
  }
  KeyHash key;
  key << batch.camera.clip_from_world << batch.camera.width << batch.camera.height << dicing_rate << targets.size();
  const auto share=budget.usage().limit/4/std::max<std::size_t>(1,targets.size());
  for(const auto i:targets) {
    const auto& r=renderables[i];
    const auto& node=source->nodes[r.node];
    DicingRequest request;
    request.primitive=std::shared_ptr<const core::GltfPrimitive>(source,&source->meshes[*node.mesh].primitives[r.primitive]);
    request.world_from_local.push_back(columns(pose.world[r.node]));
    request.rate=dicing_rate*kFilamentDicingScale;
    request.byte_budget=share;
    key << i << request.world_from_local.front();
    batch.meshes.push_back(std::move(request));
  }
  batch.key=key.value;
  if(batch.key==dicing_key) {
    if(auto result=dicer->take();result && result->key==dicing_key)apply_dicing(std::move(*result),targets);
    return;
  }
  dicing_key=batch.key;
  if(targets.empty() || !dicing_available()) {
    dicer->cancel();
    apply_dicing(DicedBatch{batch.key,{}},targets);
    return;
  }
  if(dicing_synchronous) {
    dicer->cancel();
    apply_dicing(dice_batch(batch),targets);
    return;
  }
  const bool shown=std::ranges::any_of(diced,[](const auto& mesh){return mesh!=nullptr;});
  dicer->submit(std::move(batch),!shown);
}
// Swaps the diced meshes in (the renderables keep their previous meshes until now).
void ReferenceScene::State::apply_dicing(DicedBatch result,const std::vector<std::size_t>& targets) {
  std::vector<std::unique_ptr<Geometry>> next(renderables.size());
  std::vector<core::ResourceBudget::Lease> charges(renderables.size());
  float limited=0;
  for(std::size_t k=0;k<targets.size() && k<result.meshes.size();++k) {
    auto& mesh=result.meshes[k];
    if(!mesh.fits || mesh.primitive.indices.empty())continue;
    if(mesh.limited_by_memory)limited=std::max(limited,mesh.effective_rate/kFilamentDicingScale);
    // Release this renderable's previous charge first: the new mesh replaces it.
    diced_charges[targets[k]].reset();
    try {charges[targets[k]]=budget.reserve(mesh.bytes,"diced displacement geometry");}
    catch(const std::exception&) {limited=std::max(limited,mesh.effective_rate/kFilamentDicingScale);continue;}
    next[targets[k]]=std::make_unique<Geometry>(engine,mesh.primitive,0,std::move(mesh.steps));
  }
  if(limited>0) {
    char text[96];
    std::snprintf(text,sizeof text,"Displacement detail limited by memory: %.1f px",double(limited));
    notice=text;
  } else notice.clear();
  // Rebind first, then release the old meshes: no renderable references them afterwards.
  auto old=std::exchange(diced,std::move(next));
  diced_charges=std::move(charges);
  rebind();
  old.clear();
}
ReferenceScene::ReferenceScene(filament::Engine& engine,filament::Scene& scene,std::shared_ptr<const core::GltfSource> source,
                               const core::ResourceBudget& budget,const std::filesystem::path& packages,unsigned lights)
    :state_(std::make_unique<State>(engine,scene,std::move(source),budget)) {
  using namespace filament; auto& s=*state_; require(lights>=1 && lights<=3,"glTF preview light count must be one to three");
  s.charge=std::make_shared<core::ResourceBudget::Lease>(budget.reserve(reservation(*s.source),"bounded glTF GPU assets and uploads"));
  s.materials=std::make_unique<Materials>(engine,*s.source,packages);
  s.meshes.resize(s.source->meshes.size());
  for (std::size_t mesh=0;mesh<s.meshes.size();++mesh) for (const auto& primitive:s.source->meshes[mesh].primitives) {
    // Tangent frames on UV set 0, which a graph's Normal Map derives them from by default.
    s.meshes[mesh].push_back(std::make_unique<Geometry>(engine,primitive,0));
  }
  // Until surface_materials resolves them, every primitive shows the untextured fallback.
  core::ResolvedSurfaceMaterial fallback;
  fallback.surface=core::fallback_surface_material(false);
  auto* unresolved=s.materials->get(fallback,"fallback");
  const auto& roots=s.source->scenes.at(s.source->default_scene).roots;
  const auto active=[&](std::size_t node) { while(s.source->nodes[node].parent) node=*s.source->nodes[node].parent; return std::find(roots.begin(),roots.end(),node)!=roots.end(); };
  for (std::size_t node=0;node<s.source->nodes.size();++node) {
    const auto& n=s.source->nodes[node];
    if (active(node) && n.camera && !s.camera) s.camera=node;
    if (!n.mesh) continue;
    for (std::size_t primitive=0;primitive<s.meshes[*n.mesh].size();++primitive) {
      const auto& geometry=*s.meshes[*n.mesh][primitive]; const auto& data=s.source->meshes[*n.mesh].primitives[primitive];
      const auto entity=utils::EntityManager::get().create(); s.renderables.push_back({node,primitive,entity});
      RenderableManager::Builder builder(1); builder.boundingBox(box(data.bounds))
        .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,geometry.vertices(),geometry.triangles())
        .material(0,unresolved).castShadows(true).receiveShadows(true);
      if (n.skin) builder.skinning(s.source->skins[*n.skin].joints.size());
      if (geometry.morphs()) builder.morphing(geometry.morphs());
      require(builder.build(engine,entity)==RenderableManager::Builder::Success,"Cannot create imported glTF renderable");
      engine.getTransformManager().create(entity); if(active(node)) scene.addEntity(entity);
    }
  }
  s.diced.resize(s.renderables.size());
  s.diced_charges.resize(s.renderables.size());
  s.floor=std::make_unique<Geometry>(engine,floor_primitive(),0);
  s.floor_material=MaterialInstance::duplicate(s.materials->get(core::ResolvedSurfaceMaterial{},"ground"),"Reference ground");
  s.floor_material->setParameter("baseColor",math::float4{.25f,.28f,.3f,1}); s.floor_material->setParameter("metallic",0.f);
  s.floor_entity=utils::EntityManager::get().create();
  require(RenderableManager::Builder(1).boundingBox({{0,0,0},{4,.001f,4}})
      .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,s.floor->vertices(),s.floor->triangles())
      .material(0,s.floor_material).castShadows(false).receiveShadows(true).build(engine,s.floor_entity)==RenderableManager::Builder::Success,"Cannot create glTF ground");
  engine.getTransformManager().create(s.floor_entity); scene.addEntity(s.floor_entity);
  for (unsigned i=0;i<lights;++i) {
    const auto entity=utils::EntityManager::get().create(); s.lights.push_back(entity);
    LightManager::Builder builder(i==0?LightManager::Type::DIRECTIONAL:i==1?LightManager::Type::POINT:LightManager::Type::SPOT);
    builder.color(i==1?math::float3{.35f,.55f,1.f}:math::float3{1.f,.9f,.75f}).intensity(i==0?80000.f:20000.f)
        .direction(i==2?math::float3{-1,-.4f,-1}:math::float3{-.6f,-1,-.4f}).position({3,4,3}).falloff(20).castShadows(true);
    if (i==2) builder.spotLightCone(.25f,.6f);
    require(builder.build(engine,entity)==LightManager::Builder::Success,"Cannot create glTF direct preview light"); scene.addEntity(entity);
  }
}
ReferenceScene::~ReferenceScene()=default;
void ReferenceScene::visibility(const std::vector<bool>& visible) {
  auto& s=*state_;
  if(!s.settings)return;
  const auto& roots=s.source->scenes[std::size_t(s.settings->scene)].roots;
  for(const auto& r:s.renderables) {
    auto root=r.node;while(s.source->nodes[root].parent)root=*s.source->nodes[root].parent;
    const bool in_scene=std::find(roots.begin(),roots.end(),root)!=roots.end();
    if(in_scene && (visible.empty() || (r.node<visible.size() && visible[r.node])))s.scene.addEntity(r.entity);
    else s.scene.remove(r.entity);
  }
}
void ReferenceScene::configure(const core::GltfReferenceIntent& value) {
  using namespace filament; auto& s=*state_;
  require(core::valid_gltf_intent(value),"Invalid glTF reference settings");
  require(std::size_t(value.scene)<s.source->scenes.size(),"Selected glTF scene is missing");
  require(value.clip<0 || std::size_t(value.clip)<s.source->clips.size(),"Selected glTF animation is missing");
  require(value.imported_camera<0 || (std::size_t(value.imported_camera)<s.source->nodes.size() && s.source->nodes[std::size_t(value.imported_camera)].camera),"Selected glTF camera is missing");
  if(s.settings && *s.settings==value)return;
  auto& transforms=s.engine.getTransformManager(); auto& renderables=s.engine.getRenderableManager();
  const auto& roots=s.source->scenes[std::size_t(value.scene)].roots;
  for(const auto& r:s.renderables) {
    auto root=r.node;while(s.source->nodes[root].parent)root=*s.source->nodes[root].parent;
    if(std::find(roots.begin(),roots.end(),root)!=roots.end())s.scene.addEntity(r.entity);else s.scene.remove(r.entity);
    const auto instance=renderables.getInstance(r.entity);
    renderables.setCastShadows(instance,value.shadows);renderables.setReceiveShadows(instance,value.shadows);
  }
  s.camera=value.imported_camera<0?std::nullopt:std::optional<std::size_t>(value.imported_camera);
  if(value.ground)s.scene.addEntity(s.floor_entity);else s.scene.remove(s.floor_entity);
  const auto ground=core::color_in_space(value.ground_color,core::ColorSpace::linear_srgb);
  s.floor_material->setParameter("baseColor",math::float4{float(ground.red),float(ground.green),float(ground.blue),float(ground.alpha)});
  auto floor_transform=math::mat4::translation(math::double3{0,value.ground_height,0})*math::mat4::scaling(math::double3{value.ground_size/8,1,value.ground_size/8});
  transforms.setTransform(transforms.getInstance(s.floor_entity),floor_transform);
  renderables.setReceiveShadows(renderables.getInstance(s.floor_entity),value.shadows);
  auto& manager=s.engine.getLightManager();
  for(std::size_t i=0;i<value.lights.size();++i) {
    const auto& light=value.lights[i];
    if(i>=s.lights.size())s.lights.push_back(utils::EntityManager::get().create());
    const auto entity=s.lights[i];
    if(!s.settings || s.settings->lights[i].type!=light.type || !manager.hasComponent(entity)) {
      manager.destroy(entity);
      const auto type=light.type==0?LightManager::Type::DIRECTIONAL:light.type==1?LightManager::Type::POINT:LightManager::Type::SPOT;
      require(LightManager::Builder(type).build(s.engine,entity)==LightManager::Builder::Success,"Cannot create glTF light");
    }
    if(light.enabled)s.scene.addEntity(entity);else s.scene.remove(entity);
    const auto instance=manager.getInstance(entity);
    const auto color=core::color_in_space(light.color,core::ColorSpace::linear_srgb);
    manager.setColor(instance,{float(color.red),float(color.green),float(color.blue)});
    manager.setIntensity(instance,float(light.intensity));manager.setPosition(instance,{float(light.x),float(light.y),float(light.z)});
    const double yaw=light.yaw*std::numbers::pi/180,pitch=light.pitch*std::numbers::pi/180;
    manager.setDirection(instance,{float(std::cos(pitch)*std::sin(yaw)),float(std::sin(pitch)),float(std::cos(pitch)*std::cos(yaw))});
    manager.setFalloff(instance,float(light.range));
    if(light.type==2)manager.setSpotLightCone(instance,float(std::min(light.inner_cone,light.outer_cone)*std::numbers::pi/180),float(light.outer_cone*std::numbers::pi/180));
    manager.setShadowCaster(instance,value.shadows);
    LightManager::ShadowOptions shadow;shadow.shadowBulbRadius=float(.02*value.shadow_softness);manager.setShadowOptions(instance,shadow);
  }
  s.settings=value;display(static_cast<Display>(value.display));
}

void ReferenceScene::seek(double seconds,filament::Camera& camera,double aspect,bool native_camera_assigned) {
  using namespace filament; auto& s=*state_; const auto begin=std::chrono::steady_clock::now();
  const auto pose=core::sample_gltf_pose(*s.source,s.settings?(s.settings->clip<0?std::nullopt:std::optional<std::size_t>(s.settings->clip)):(s.source->clips.empty()?std::nullopt:std::optional<std::size_t>(0)),seconds);
  auto& transforms=s.engine.getTransformManager(); auto& renderables=s.engine.getRenderableManager();
  std::map<std::size_t,std::vector<math::mat4f>> bones; std::map<std::size_t,Box> bounds;
  if (s.camera) {
    const auto& descriptor=s.source->cameras[*s.source->nodes[*s.camera].camera];
    camera.setModelMatrix(matrix(pose.world[*s.camera]));
    camera.setCustomProjection(matrix(core::gltf_camera_projection(descriptor,aspect)),descriptor.near_plane,
                               descriptor.far_plane?descriptor.far_plane:std::numeric_limits<double>::infinity());
  } else if(!native_camera_assigned) { camera.lookAt({0,2,8},{0,2,0}); camera.setProjection(40,aspect,.01,1000); }
  // Before posing: swapping a morphed mesh's dicing in makes a new renderable (rebind).
  s.update_dicing(camera,pose);
  for (const auto& r:s.renderables) {
    const auto instance=renderables.getInstance(r.entity); const auto& node=s.source->nodes[r.node];
    transforms.setTransform(transforms.getInstance(r.entity),matrix(pose.world[r.node]));
    if (!bounds.contains(r.node)) bounds.emplace(r.node,box(core::gltf_node_bounds(*s.source,pose,r.node)));
    renderables.setAxisAlignedBoundingBox(instance,bounds.at(r.node));
    if (node.skin) {
      if (!bones.contains(r.node)) {
        auto& palette=bones[r.node];
        for (const auto& value:core::gltf_skin_palette(*s.source,pose,r.node)) palette.emplace_back(matrix(value));
      }
      const auto& palette=bones.at(r.node); renderables.setBones(instance,palette.data(),palette.size());
    }
    if (!pose.weights[r.node].empty()) {
      std::vector<float> weights; weights.reserve(pose.weights[r.node].size());
      for(double value:pose.weights[r.node]) weights.push_back(float(value));
      renderables.setMorphWeights(instance,weights.data(),weights.size());
    }
  }
  s.evaluation=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
}
void ReferenceScene::surface_materials(const std::vector<std::vector<core::ResolvedSurfaceMaterial>>& values) {
  auto& s=*state_;
  if(s.resolved==values && !s.live_changed)return;
  s.live_changed=false;
  ++s.texture_generation;
  // Imported images from other references need their own GPU admission charge.
  for(const auto& slots:values)for(const auto& value:slots) {
    if(value.field_map) {
      const auto key=std::pair{"field:"+std::to_string(reinterpret_cast<std::uintptr_t>(value.field_map.get())),false};
      s.texture_charge_seen[key]=s.texture_generation;
      if(!s.texture_charges->contains(key))s.texture_charges->emplace(key,s.budget.reserve(std::size_t(value.field_map->width)*value.field_map->height*32,"Material Field map and upload"));
    }
    // A Material's textures are its graph's texture table (shader-graph.md 6.5).
    const auto& origin=value.texture_source?*value.texture_source:*s.source;
    for(const auto& slot:value.program_textures) {
      const auto& binding=slot.binding;
      const auto live=std::ranges::find(s.live,binding.artboard,&Materials::LiveArtwork::artboard);
      if(binding.artboard.empty() || live==s.live.end())continue;
      const auto key=std::pair{"live:"+live->identity,false};
      s.texture_charge_seen[key]=s.texture_generation;
      if(!s.texture_charges->contains(key))
        s.texture_charges->emplace(key,s.budget.reserve(std::size_t(live->width)*live->height*32,"live Material channel texture"));
    }
    for(const auto& slot:value.program_textures)if(slot.binding.image || (slot.binding.texture && &origin!=s.source.get())) {
      const auto& binding=slot.binding;
      const auto image=binding.texture?origin.textures.at(*binding.texture).image:0;
      const auto key=std::pair{binding.image?binding.image_revision:origin.fingerprint+":"+std::to_string(image),slot.color};
      s.texture_charge_seen[key]=s.texture_generation;
      if(s.texture_charges->contains(key))continue;
      const auto size=image_io::inspect_texture(binding.image?binding.image->bytes:origin.images.at(image).encoded);
      require(size.width<=8192 && size.height<=8192,"glTF material texture exceeds 8192 pixels");
      s.texture_charges->emplace(key,s.budget.reserve(std::size_t(size.width)*size.height*32+std::size_t(size.width)*32,"resolved glTF material texture"));
    }
  }
  state_->resolved=values;display(state_->mode);
  for(auto it=s.texture_charges->begin();it!=s.texture_charges->end();) {
    if(s.texture_charge_seen.at(it->first)+1<s.texture_generation) {
      s.texture_charge_seen.erase(it->first);it=s.texture_charges->erase(it);
    } else ++it;
  }
}
void ReferenceScene::field_provider(Materials::FieldProvider provider) {state_->materials->field_provider(std::move(provider));}
void ReferenceScene::live_artwork(std::vector<Materials::LiveArtwork> artwork) {
  auto& s=*state_;
  const auto same=[](const Materials::LiveArtwork& a,const Materials::LiveArtwork& b) {
    return a.artboard==b.artboard && a.identity==b.identity;
  };
  if(!std::ranges::equal(s.live,artwork,same))s.live_changed=true;
  s.live=artwork;
  s.materials->live_artwork(std::move(artwork));
}
void ReferenceScene::display(Display mode) {
  auto& s=*state_;
  s.mode=mode;
  s.rebind();
}
// Binds every renderable's mesh (its diced mesh when it has one) and Material instance.
void ReferenceScene::State::rebind() {
  auto& manager=engine.getRenderableManager();
  materials->begin_update();
  for (std::size_t i=0;i<renderables.size();++i) {
    const auto& r=renderables[i];
    const auto& node=source->nodes[r.node];
    const bool diced_mesh=i<diced.size() && diced[i];
    const auto* geometry_pointer=diced_mesh?diced[i].get():meshes[*node.mesh][r.primitive].get();
    // A Material reading Wireframe draws the primitive's corner copy (wire_primitive).
    if(!diced_mesh && mode!=Display::wireframe && reads_wireframe(i)) {
      if(const auto* wire=wire_geometry(i))geometry_pointer=wire;
    }
    const auto& geometry=*geometry_pointer;
    // A renderable keeps the morph buffer it was built with: a morphed mesh swapped for its
    // dicing (or back) needs a new renderable. seek() poses it after update_dicing.
    if(geometry.morphs() && manager.getMorphTargetBuffer(manager.getInstance(renderables[i].entity))!=geometry.morphs())
      rebuild(i,geometry);
    const auto instance=manager.getInstance(r.entity);
    const bool wireframe=mode==Display::wireframe;
    manager.setGeometryAt(instance,0,wireframe?filament::RenderableManager::PrimitiveType::LINES:filament::RenderableManager::PrimitiveType::TRIANGLES,
                          geometry.vertices(),wireframe?geometry.lines():geometry.triangles(),
                          0,geometry.triangle_indices()*(wireframe?2:1));
    // Displaced vertices leave the base mesh's box: the vertex stage moves them.
    manager.setCulling(instance,!diced_mesh);
    core::ResolvedSurfaceMaterial value;
    if(r.node<resolved.size() && r.primitive<resolved[r.node].size())value=resolved[r.node][r.primitive];
    else value.surface=core::fallback_surface_material(false);
    const auto identity=std::to_string(r.node)+":"+std::to_string(r.primitive)+":"+value.material.text()+":"+value.tag.text();
    const bool maps=!settings || settings->maps;
    auto* material=materials->get(value,identity,mode!=Display::shaded,maps,false,diced_mesh);
    // Texture Coordinate Generated (shader-graph.md 5.3): the primitive's own box, in Object
    // space as shader inputs read it: document pixels of the source's metres, Y and Z flipped
    // (gltf_source_to_spatial, as solid::Material::program_object). Camera and Window take this
    // view's camera.
    const auto& bounds=source->meshes[*node.mesh].primitives[r.primitive].bounds;
    const double units=core::gltf_source_to_spatial().m[0];
    float generated[9]{0,0,0,.5f,.5f,.5f,float(units),float(-units),float(-units)};
    if(bounds.valid) {
      const double minimum[3]{bounds.minimum[0]*units,-bounds.maximum[1]*units,-bounds.maximum[2]*units};
      for(unsigned axis=0;axis<3;++axis) {
        const double extent=(bounds.maximum[axis]-bounds.minimum[axis])*units;
        if(!(extent>1e-6) || !std::isfinite(extent))continue;
        generated[axis]=float(1/extent);
        generated[3+axis]=float(-minimum[axis]/extent);
      }
    }
    Materials::coordinates(*material,generated,nullptr);
    manager.setMaterialInstanceAt(instance,0,material);
  }
  materials->end_update();
}
void ReferenceScene::State::rebuild(std::size_t index,const Geometry& geometry) {
  using namespace filament;
  auto& r=renderables[index];
  const auto& node=source->nodes[r.node];
  const auto& data=source->meshes[*node.mesh].primitives[r.primitive];
  auto& transforms=engine.getTransformManager();
  const bool shown=scene.hasEntity(r.entity);
  const auto transform=transforms.getTransform(transforms.getInstance(r.entity));
  const auto entity=utils::EntityManager::get().create();
  RenderableManager::Builder builder(1);
  builder.boundingBox(box(data.bounds))
      .geometry(0,RenderableManager::PrimitiveType::TRIANGLES,geometry.vertices(),geometry.triangles())
      .castShadows(true).receiveShadows(true);
  if(node.skin)builder.skinning(source->skins[*node.skin].joints.size());
  builder.morphing(geometry.morphs());
  require(builder.build(engine,entity)==RenderableManager::Builder::Success,"Cannot create imported glTF renderable");
  transforms.create(entity,{},transform);
  if(shown)scene.addEntity(entity);
  scene.remove(r.entity);
  engine.destroy(r.entity);
  utils::EntityManager::get().destroy(r.entity);
  r.entity=entity;
}
// The primitive's corner copy for the Wireframe node, built once. glTF has no polygons, so its
// hidden edges are derived from the triangles. Over the budget the base mesh stays (no edges).
const Geometry* ReferenceScene::State::wire_geometry(std::size_t index) {
  if(wires.size()<renderables.size()) {
    wires.resize(renderables.size());
    wire_charges.resize(renderables.size());
  }
  if(wires[index])return wires[index].get();
  const auto& r=renderables[index];
  const auto& data=source->meshes[*source->nodes[r.node].mesh].primitives[r.primitive];
  std::vector<solid::Vec3> positions;
  positions.reserve(data.vertices.size());
  for(const auto& vertex:data.vertices)positions.push_back({vertex.position[0],vertex.position[1],vertex.position[2]});
  std::vector<solid::Triangle> triangles;
  triangles.reserve(data.indices.size()/3);
  for(std::size_t k=0;k+2<data.indices.size();k+=3)triangles.push_back({data.indices[k],data.indices[k+1],data.indices[k+2]});
  std::vector<WireCorner> corners;
  const auto wire=wire_primitive(data,solid::derive_hidden_edges(positions,triangles),corners);
  const auto bytes=wire.vertices.size()*(sizeof(core::GltfVertex)+sizeof(WireCorner))+wire.indices.size()*sizeof(std::uint32_t)*3;
  try {
    wire_charges[index]=budget.reserve(bytes,"Wireframe glTF geometry");
  } catch(const core::ResourceLimit&) {
    return nullptr;
  }
  // Tangent frames on UV set 0, as the base meshes'.
  wires[index]=std::make_unique<Geometry>(engine,wire,0,std::vector<DisplacementSteps>{},std::move(corners));
  return wires[index].get();
}
void ReferenceScene::dicing(float rate,unsigned width,unsigned height,bool synchronous) {
  auto& s=*state_;
  s.dicing_rate=std::clamp(std::isfinite(rate)?rate:1.f,.5f,64.f);
  s.film_width=std::max(1u,width);
  s.film_height=std::max(1u,height);
  s.dicing_synchronous=synchronous;
}
void ReferenceScene::geometry_ready(std::function<void()> ready) {state_->dicer->ready(std::move(ready));}
bool ReferenceScene::dicing_pending() const {return state_->dicer->busy();}
std::string ReferenceScene::dicing_notice() const {return state_->notice;}
std::shared_ptr<void> ReferenceScene::retirement_hold() const {return std::make_shared<std::pair<std::shared_ptr<core::ResourceBudget::Lease>,std::shared_ptr<State::TextureCharges>>>(state_->charge,state_->texture_charges);}
double ReferenceScene::evaluation_ms() const {return state_->evaluation;}
}
