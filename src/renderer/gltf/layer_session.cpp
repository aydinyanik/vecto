#include "vecto/platform/environment.hpp"
#include "participant_capture.hpp"
#include "card_partition.hpp"
#include "layer_session.hpp"
#include "layer_scene.hpp"
#include "layer_environment.hpp"
#include "frame_platform.hpp"
#include "render_session.hpp"
#include "solid/render/solid_scene_cache.hpp"
#include "solid/render/environment_cache.hpp"
#include "solid/render/catcher_shadow_source.hpp"
#include <filament/Engine.h>
#include <filament/Scene.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <filament/Renderer.h>
#include <filament/Camera.h>
#include <filament/SwapChain.h>
#include <backend/PixelBufferDescriptor.h>
#include <utils/EntityManager.h>
#include <math/mat4.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <filesystem>
#include <limits>
#include <optional>
#include <cstdio>
#include <cstdlib>
namespace vecto::renderer::gltf {
namespace {
std::atomic<std::uint64_t> engines{},material_uploads{},target_rebinds{},rendered_frames{},gpu_samples{},gpu_ns{},worker_ns{};
// Applies the layer camera; returns its near and far clip as linear camera depth in the ray
// camera's view units (the depth a 3D Particle System compares against, particles-3d-gltf.md 4.1).
std::array<double,2> camera(filament::Camera& target,const solid::RayCamera& c,const solid::Scene& scene) {
  using filament::math::mat4;mat4 model;
  const double scale=c.world_per_view;
  for(unsigned row=0;row<3;++row) {
    for(unsigned col=0;col<3;++col)model[col][row]=c.world_from_view[row*4+col]*(col==0?1:-1)/scale;
    model[3][row]=c.world_from_view[row*4+3];
  }
  const double det=double(c.film[0])*c.film[4]-double(c.film[1])*c.film[3];
  require(std::abs(det)>1e-12,"Filament camera film is singular");
  require(c.lens_model==~0u,"Filament layer lens distortion is not available");
  const double a=c.film[4]/det,b=-c.film[1]/det,d=-c.film[3]/det,e=c.film[0]/det;
  const double u=a*(c.cx-c.film[2])+b*(c.cy-c.film[5]),v=d*(c.cx-c.film[2])+e*(c.cy-c.film[5]);
  mat4 projection(0.0);const double near=c.orthographic?double(c.origin_depth)*scale:(c.origin_depth>0?double(c.origin_depth)*scale:.0001);
  // A far depth of 0 means unbounded (ray_camera.hpp). The implicit front view starts its
  // rays at a negative depth, so comparing 0 with that start would take it for a far plane.
  const bool bounded=c.far_depth>0 && c.far_depth>c.origin_depth;
  const double far=bounded?double(c.far_depth)*scale:std::max(100000.,near+100000.);
  require(std::isfinite(near) && std::isfinite(far) && far>std::max(near,0.) && far<=std::numeric_limits<float>::max(),"Filament camera depth range is invalid");
  projection[0][0]=2*a*c.fx;projection[1][0]=-2*b*c.fy;
  projection[0][1]=-2*d*c.fx;projection[1][1]=2*e*c.fy;
  if(c.orthographic) {
    projection[0][0]/=scale;projection[1][0]/=scale;projection[0][1]/=scale;projection[1][1]/=scale;
    projection[3][0]=2*u-1;projection[3][1]=1-2*v;projection[2][2]=-2/(far-near);projection[3][2]=-(far+near)/(far-near);projection[3][3]=1;
  } else {
    projection[2][0]=1-2*u;projection[2][1]=2*v-1;projection[2][2]=-(far+near)/(far-near);projection[3][2]=-2*far*near/(far-near);projection[2][3]=-1;
  }
  // Filament converts the culling matrix to float before constructing planes.
  // Authored far/near ratios can round its far plane to zero even though raster
  // depth is valid. Fit only the disposable culling range to actual mesh bounds;
  // retain the authored projection and clipping for rasterization.
  const auto view=inverse(model);double first=std::numeric_limits<double>::infinity(),last=-first;
  for(const auto& instance:scene.instances) {
    if(!(instance.visibility_mask&solid::kVisibilityCamera) || instance.light_index!=~0u)continue;
    const auto& m=instance.world_from_local.values;
    for(const auto p:scene.meshes.at(instance.mesh)->vertices) {
      const filament::math::double4 world{m[0]*p.x+m[1]*p.y+m[2]*p.z+m[3],m[4]*p.x+m[5]*p.y+m[6]*p.z+m[7],m[8]*p.x+m[9]*p.y+m[10]*p.z+m[11],1};
      const double depth=-(view*world).z;first=std::min(first,depth);last=std::max(last,depth);
    }
  }
  auto culling=projection;
  if(!c.orthographic && std::isfinite(first) && last>near) {
    const double cnear=first>near?std::max(near,first*.5):near;
    const double cfar=std::min(far,std::max(cnear*2,last+std::max(1.,std::abs(last)*.01)));
    if(cfar>cnear && cfar/cnear<1000000.) {
      culling[2][2]=-(cfar+cnear)/(cfar-cnear);culling[3][2]=-2*cfar*cnear/(cfar-cnear);
    } else {
      // A camera-straddling bound can retain an extreme range. Both depth planes
      // conservatively become the front half-space; side planes still cull and
      // the GPU applies the unchanged authored near/far clip.
      culling[2][2]=0;culling[3][2]=0;
    }
  }
  target.setModelMatrix(model);target.setCustomProjection(projection,culling,near,far);
  return {near/scale,far/scale};
}
std::size_t scene_bytes(const solid::Scene& scene) {
  // BSP node/vertex/work limits bound fragment CPU/GPU storage and upload staging.
  // Reserve before construction; camera-only navigation reuses these fragments.
  std::size_t bytes=(64ULL<<20)+CardPartition::budget_bytes+LayerEnvironment::budget_bytes;
  for(const auto& mesh:scene.meshes)bytes+=mesh->triangles.size()*3*512;
  // GPU programs keep CPU pixels lazy. Charge upload/storage from the immutable
  // extent without materializing the reference buffer on the preview worker.
  for(const auto& field:scene.mapping_fields)bytes+=std::size_t(field.map->width)*field.map->height*32;
  for(const auto& texture:scene.textures)bytes+=std::size_t(texture->width)*texture->height*32;
  return bytes;
}
std::size_t engine_bytes(unsigned width,unsigned height) {
  require(width && height && width<=8192 && height<=8192,"Filament layer target extent exceeds the 8192-pixel limit");
  // The engine alone: four-sample colour and depth transients (48 B/px), shadow maps,
  // pipelines, staging and the driver's per-device memory. The platform ring charges
  // its own targets. Measured on 2026-11-11 (RTX 4090, three layers with
  // full-artboard shadow catchers): about 133 MiB fixed and 143 B/px per session in
  // all. The export renderer's 8K envelope (768 MiB) with the targets charged a
  // second time admitted only two such layers in the 4 GiB viewport budget.
  return (256ULL<<20)+std::size_t(width)*height*48;
}
}
struct LayerSession::State final {
  core::ResourceBudget budget;core::ResourceBudget::Lease driver,assets;
  const bool timing{vecto::platform::environment_set("VECTO_GLTF_DESKTOP_TIMING") || vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE")};
  const bool latency_trace{vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE")};
  std::uint32_t last_gpu_frame{};bool has_gpu_frame{};
  FramePlatform platform;
  filament::Engine* engine{};filament::Renderer* renderer{};filament::Scene* scene{};
  filament::View* view{};filament::Camera* camera{};filament::SwapChain* swapchain{};
  utils::Entity camera_entity;
  solid::EnvironmentCache environment;solid::SolidSceneCache cache;
  std::unique_ptr<LayerScene> contents;
  std::function<void()> geometry_ready; // LayerSession::geometry_ready, handed to `contents`
  // Catcher shadow sources (CPU, camera-independent) and the inputs they were built from.
  std::shared_ptr<const solid::CatcherShadowSet> shadows;std::optional<std::uint64_t> shadow_key;
  std::unique_ptr<ParticipantCapture> participant_capture;
  // Region depth captures by film size (coarse and full progressive levels alternate while
  // navigating); reallocating one capture per switch stalled on engine->flushAndWait().
  std::array<std::unique_ptr<ParticipantCapture>,2> depth_captures;std::array<std::array<unsigned,2>,2> depth_sizes{};unsigned depth_next{};
  ParticipantCapture& depth_capture(unsigned width,unsigned height) {
    for(std::size_t k=0;k<depth_captures.size();++k)if(depth_captures[k] && depth_sizes[k]==std::array{width,height})return *depth_captures[k];
    const auto slot=depth_next++%depth_captures.size();
    if(!depth_captures[slot])depth_captures[slot]=std::make_unique<ParticipantCapture>(*engine,*scene,*camera,budget,
        material_package_folder());
    depth_captures[slot]->prepare(width,height);depth_sizes[slot]={width,height};
    return *depth_captures[slot];
  }
  State(unsigned w,unsigned h,std::shared_ptr<CanvasBridge> bridge,const core::ResourceBudget& b)
    :budget(b),driver(b.reserve(engine_bytes(w,h),"native Filament engine")),
     platform({w,h},std::move(bridge),[b](VkDeviceSize bytes){return std::make_shared<core::ResourceBudget::Lease>(b.reserve(bytes,"native Filament target"));}) {
    try {
    engine=filament::Engine::Builder().backend(filament::Engine::Backend::VULKAN).platform(&platform).build();require(engine,"Filament Vulkan engine unavailable");++engines;
    renderer=engine->createRenderer();scene=engine->createScene();view=engine->createView();camera_entity=utils::EntityManager::get().create();camera=engine->createCamera(camera_entity);camera->setExposure(1);
    view->setScene(scene);view->setCamera(camera);view->setViewport({0,0,w,h});view->setPostProcessingEnabled(false);view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
    filament::MultiSampleAntiAliasingOptions aa;aa.enabled=true;aa.sampleCount=4;view->setMultiSampleAntiAliasingOptions(aa);
    // Native document cameras may lie beyond Filament's default 100 m light grid.
    // Filament clamps this positive range to the current camera before froxel math.
    view->setDynamicLightingOptions(.0001f,std::numeric_limits<float>::max());
    view->setAntiAliasing(filament::AntiAliasing::NONE);view->setDithering(filament::Dithering::NONE);view->setShadowingEnabled(true);
    filament::Renderer::ClearOptions clear;clear.clear=true;clear.discard=true;clear.clearColor={0,0,0,0};renderer->setClearOptions(clear);
    platform.prepare();swapchain=engine->createSwapChain(this,filament::SwapChain::CONFIG_TRANSPARENT);engine->flushAndWait();
    }catch(...){cleanup();throw;}
  }
  ~State(){cleanup();}
  void cleanup(){if(!engine)return;engine->flushAndWait();contents.reset();participant_capture.reset();for(auto& capture:depth_captures)capture.reset();if(swapchain)engine->destroy(swapchain);else platform.release_prepared();if(view)engine->destroy(view);if(scene)engine->destroy(scene);if(camera_entity){engine->destroyCameraComponent(camera_entity);utils::EntityManager::get().destroy(camera_entity);}if(renderer)engine->destroy(renderer);filament::Engine::destroy(&engine);}
};
LayerSession::LayerSession(unsigned w,unsigned h,std::shared_ptr<CanvasBridge> bridge,const core::ResourceBudget& budget):state_(std::make_unique<State>(w,h,std::move(bridge),budget)){}
LayerSession::~LayerSession()=default;
LayerLifetimeStats layer_lifetime_stats(){return {engines.load(),material_uploads.load(),target_rebinds.load(),rendered_frames.load(),gpu_samples.load(),gpu_ns.load(),worker_ns.load()};}
void LayerSession::resize(unsigned width,unsigned height,std::shared_ptr<CanvasBridge> bridge){
  auto& s=*state_;
  s.engine->flushAndWait();
  s.driver.resize(engine_bytes(width,height),"native Filament engine");
  s.platform.rebind({width,height},std::move(bridge));
  s.view->setViewport({0,0,width,height});s.engine->flushAndWait();++target_rebinds;
  if(vecto::platform::environment_set("VECTO_FILAMENT_LIFETIME_DIAGNOSTIC"))std::fprintf(stderr,"Filament lifetime resize=%ux%u budget=%zu peak=%zu\n",width,height,s.budget.usage().used,s.budget.usage().peak);
}
void LayerSession::request(std::uint64_t epoch){state_->platform.request(epoch);}
bool LayerSession::can_render(){return state_->platform.can_render();}
bool LayerSession::pending()const{return state_->platform.pending();}
void LayerSession::geometry_ready(std::function<void()> ready) {
  state_->geometry_ready=std::move(ready);
  if(state_->contents)state_->contents->geometry_ready(state_->geometry_ready);
}
bool LayerSession::dicing_pending()const{return state_->contents && state_->contents->dicing_pending();}
std::string LayerSession::dicing_notice()const{return state_->contents?state_->contents->dicing_notice():std::string{};}
std::uint64_t LayerSession::completed()const{return state_->platform.completed();}
bool LayerSession::render(solid::SolidFrameInput input,std::uint64_t epoch,const ShadowSink& shadow_sink){
  const auto started=std::chrono::steady_clock::now();
  auto& s=*state_;s.environment.resolve(input);if(!s.environment.error().empty())throw std::runtime_error(s.environment.error());
  // Raster regions have no receiver texture. Keep their changing identity out
  // of the transport cache, which treats traced primary prefixes as materials.
  const auto region=std::move(input.primary_region);
  const auto changes=s.cache.update(input);
  const auto cached=std::chrono::steady_clock::now();
  // The catcher is not drawn by Filament: its shadows come from catcher-space maps the
  // canvas applies (solids-3d.md). They change with geometry, catchers, lights and AO,
  // never with the camera; mesh replacement is the one input the key leaves to `changes`.
  if(const auto key=solid::catcher_shadow_key(s.cache.scene(),input.catchers);changes.meshes || s.shadow_key!=key) {
    s.shadows=solid::build_catcher_shadows(s.cache.scene(),input.catchers);
    s.shadow_key=key;
    if(vecto::platform::environment_set("VECTO_CATCHER_SHADOW_TRACE")) {
      const auto built_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-cached).count();
      std::fprintf(stderr,"Filament catcher shadows catchers=%zu build_ms=%.3f\n",s.shadows?s.shadows->catchers.size():0,built_ms);
    }
  }
  if(shadow_sink)shadow_sink(s.shadows);
  double synchronize_ms{};
  const auto ray_camera=s.cache.ray_camera(input.camera,input.film);
  const bool repartition=s.contents && s.contents->prepare_partition(s.cache.scene(),ray_camera,input.material_field_lens);
  if(changes.any() || !s.contents || repartition) {
    const auto synchronize_begin=std::chrono::steady_clock::now();s.engine->flushAndWait();
    synchronize_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-synchronize_begin).count();
    const auto bytes=scene_bytes(s.cache.scene())+(s.contents?s.contents->retained_texture_bytes(s.cache.scene()):0);
    if(!s.contents)s.assets=s.budget.reserve(bytes,"native Filament geometry and material uploads");
    else s.assets.resize(std::max(bytes,s.assets.bytes()),"native Filament geometry and material uploads");
    if(!s.contents || changes.materials)++material_uploads;
    const auto packages=material_package_folder();
    if(s.contents)s.contents->update(s.cache.scene(),packages,changes.materials,changes.environment);
    else {
      s.contents=std::make_unique<LayerScene>(*s.engine,*s.scene,s.platform,s.cache.scene(),ray_camera,packages,input.material_field_lens);
      s.contents->geometry_ready(s.geometry_ready);
    }
    s.assets.resize(bytes,"native Filament geometry and material uploads");
  }
  // Region changes only alter camera membership; retain the complete scene cache,
  // materials, lights and mesh uploads across consecutive paint/depth regions.
  const auto uploaded=std::chrono::steady_clock::now();
  s.contents->select_region(region.get(),ray_camera);
  const auto depth_range=camera(*s.camera,ray_camera,s.cache.scene());
  if(input.region_depth && (input.raster_batch || input.width%2))throw std::runtime_error("Region depth request dimensions mismatch");
  const unsigned film_width=input.region_depth?input.width/2:input.width;
  if(!input.raster_batch)s.view->setViewport({0,0,film_width,input.height});
  // Displacement (SG-007): view frames dice for their camera; participant and depth captures
  // draw the view's dicing. A finished dicing rebuilds the entities, then the region again.
  if(!input.raster_batch && !input.region_depth &&
     s.contents->dice(*s.camera,film_width,input.height,s.cache.scene(),s.budget)) {
    s.engine->flushAndWait();
    s.contents->update(s.cache.scene(),material_package_folder(),false,false);
    s.contents->select_region(region.get(),ray_camera);
  }
  if(input.raster_batch) {
    const auto& batch=*input.raster_batch;
    if(batch.records.empty() || batch.records.size()>64 || input.width!=batch.width*2 || input.height!=batch.height*batch.records.size())
      throw std::runtime_error("Participant color/depth batch dimensions mismatch");
    if(!s.participant_capture)s.participant_capture=std::make_unique<ParticipantCapture>(*s.engine,*s.scene,*s.camera,s.budget,
        material_package_folder());
    s.participant_capture->prepare(batch.width,batch.height);
    // Filament uploads material uniforms at beginFrame. Allocate and set every
    // capture clone before that upload; per-view selection below changes only
    // scene membership/bindings and repeats the already uploaded values.
    for(const auto& record:batch.records)s.contents->select_participant(record);
  }
  if(input.region_depth) {
    s.depth_capture(film_width,input.height).linear_depth(true,float(depth_range[0]),float(depth_range[1]),ray_camera.orthographic!=0,
        s.contents->shadow_exclusions());
  }
  if(vecto::platform::environment_set("VECTO_FILAMENT_LAYER_DIAGNOSTIC")) {
    const auto& scene=s.cache.scene();std::fprintf(stderr,"Filament layer meshes=%zu instances=%zu materials=%zu lights=%zu\n",scene.meshes.size(),scene.instances.size(),scene.materials.size(),scene.lights.size());
    const auto projection=s.camera->getProjectionMatrix()*s.camera->getViewMatrix();
    for(std::size_t i=0;i<std::min(std::size_t(3),scene.instances.size());++i){const auto& instance=scene.instances[i];const auto p=scene.meshes[instance.mesh]->vertices.front();const auto& m=instance.world_from_local.values;
      const filament::math::double4 world{m[0]*p.x+m[1]*p.y+m[2]*p.z+m[3],m[4]*p.x+m[5]*p.y+m[6]*p.z+m[7],m[8]*p.x+m[9]*p.y+m[10]*p.z+m[11],1};const auto clip=projection*world;
      std::fprintf(stderr,"Filament mesh=%u mask=%u light=%u world=%.3f,%.3f,%.3f clip=%.3f,%.3f,%.3f,%.3f\n",instance.mesh,unsigned(instance.visibility_mask),instance.light_index,world.x,world.y,world.z,clip.x,clip.y,clip.z,clip.w);
    }
  }
  s.platform.submitted(epoch);
  if(!s.renderer->beginFrame(s.swapchain)){s.engine->flush();return false;}
  if(input.raster_batch) {
    const auto& records=input.raster_batch->records;
    for(std::size_t row=0;row<records.size();++row) {
      s.contents->select_participant(records[row]);
      s.participant_capture->render(*s.renderer,unsigned(row),unsigned(records.size()));
    }
  }
  else s.renderer->render(s.view);
  if(input.region_depth)s.depth_capture(film_width,input.height).render_depth(*s.renderer);
  std::vector<std::array<float,4>> diagnostic;
  if(vecto::platform::environment_set("VECTO_FILAMENT_LAYER_DIAGNOSTIC")) {
    diagnostic.resize(std::size_t(input.width)*input.height);
    filament::backend::PixelBufferDescriptor buffer(diagnostic.data(),diagnostic.size()*sizeof(diagnostic[0]),filament::backend::PixelDataFormat::RGBA,filament::backend::PixelDataType::FLOAT);
    s.renderer->readPixels(0,0,input.width,input.height,std::move(buffer));
  }
  s.renderer->endFrame();s.engine->flush();
  if(!diagnostic.empty()){s.engine->flushAndWait();std::size_t covered{};float alpha{},rgb{};for(const auto& p:diagnostic){covered+=p[3]>.01f;alpha=std::max(alpha,p[3]);rgb=std::max({rgb,p[0],p[1],p[2]});}std::fprintf(stderr,"Filament pixels covered=%zu max_alpha=%.6f max_rgb=%.6f\n",covered,alpha,rgb);}
  ++rendered_frames;
  if(s.timing) {
    worker_ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
    for(const auto& info:s.renderer->getFrameInfoHistory(s.renderer->getMaxFrameHistorySize())) {
      if(info.gpuFrameDuration<0 || (s.has_gpu_frame && info.frameId<=s.last_gpu_frame))continue;
      gpu_ns=static_cast<std::uint64_t>(info.gpuFrameDuration);++gpu_samples;
      s.last_gpu_frame=info.frameId;s.has_gpu_frame=true;
    }
  }
  if(s.latency_trace)std::fprintf(stderr,"Filament latency stage=worker request=%llu begin_us=%lld cache_ms=%.3f geometry_ms=%.3f synchronize_ms=%.3f render_ms=%.3f total_ms=%.3f gpu_ms=%.3f gpu_samples=%llu\n",
    static_cast<unsigned long long>(epoch),static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(started.time_since_epoch()).count()),
    std::chrono::duration<double,std::milli>(cached-started).count(),std::chrono::duration<double,std::milli>(uploaded-cached).count(),synchronize_ms,
    std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-uploaded).count(),worker_ns.load()/1e6,gpu_ns.load()/1e6,static_cast<unsigned long long>(gpu_samples.load()));
  if(vecto::platform::environment_set("VECTO_FILAMENT_LIFETIME_DIAGNOSTIC"))std::fprintf(stderr,"Filament lifetime frame=%llu ms=%.3f materials=%d environment=%d budget=%zu peak=%zu\n",static_cast<unsigned long long>(epoch),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count(),changes.materials,changes.environment,s.budget.usage().used,s.budget.usage().peak);
  return true;
}
}
