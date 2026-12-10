#include "render.hpp"
#include "render_test_hooks.hpp"
#include "scene_validation.hpp"
#include "film_path.hpp"
#include "primary_path.hpp"
#include "primary_composition.hpp"
#include "catcher_composite.hpp"
#include "color.hpp"
#include "cpu_denoiser.hpp"
#include "embree_runtime.hpp"
#include "cpu_film_state.hpp"
#include "cpu_scene_state.hpp"
#include "preview_memory.hpp"
#include "micro_displacement.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace vecto::solid {
namespace {
using Clock=std::chrono::steady_clock;
struct PrimaryQueryContext final {
  RTCRayQueryContext context;
  const CpuSceneState* state{};
  const PrimaryContribution* records{};
  unsigned count{}, region{};
};
void primary_filter(const RTCFilterFunctionNArguments* args) {
  const auto& query=*reinterpret_cast<const PrimaryQueryContext*>(args->context);
  for (unsigned lane=0;lane<args->N;++lane) {
    if (!args->valid[lane]) continue;
    const auto index=query.state->instance_index(RTCHitN_instID(args->hit,args->N,lane,0),
        RTCHitN_instPrimID(args->hit,args->N,lane,0));
    const auto& instance=query.state->source.instances[index];
    bool reject=instance.primary_region!=query.region || instance.participant==~0u || instance.light_index!=~0u;
    for (unsigned n=0;!reject && n<query.count;++n) reject=query.records[n].participant==instance.participant;
    if (reject) args->valid[lane]=0;
  }
}
}
struct CpuRenderer::Impl : CpuFilmState, CpuSceneState {
  EmbreeRuntime& api{embree_runtime()};
  std::shared_ptr<RenderBudget> budget{std::make_shared<RenderBudget>()};
  RTCDevice device{};
  std::unordered_map<const Mesh*, std::shared_ptr<CpuMesh>> mesh_pool;
  std::unordered_map<RenderSceneKey, CpuSceneState, RenderSceneKeyHash> scenes;
  std::unordered_map<RenderFilmKey, CpuFilmState, RenderFilmKeyHash> films;
  std::optional<RenderSceneKey> selected_scene;
  std::optional<RenderFilmKey> selected_film;
  unsigned rebuilt{}, thread_count{std::max(1u,std::thread::hardware_concurrency())};
  std::atomic_size_t acceleration_bytes{};
  std::mutex allocation_mutex;
  std::shared_ptr<RenderBudget::Reservation> acceleration_reservation,arena_reservation;
  std::atomic_size_t next_pixel{};
  Clock::time_point deadline;
  double elapsed{};
  std::mutex mutex;
  std::condition_variable start,done;
  unsigned generation{},running{};
  bool stopping{};
  std::vector<std::jthread> workers;
  std::unique_ptr<CpuDenoiser> denoiser;
  std::atomic_bool primary_overflow{};
  struct PrimaryArena {std::vector<PrimaryContribution> records;std::vector<PrimaryReceiverContribution> receivers;};
  std::vector<PrimaryArena> primary_arenas;
  void park_film() {
    if (!selected_film) return;
    saved_next_pixel = next_pixel.load();
    films.insert_or_assign(*selected_film, std::move(static_cast<CpuFilmState&>(*this)));
    static_cast<CpuFilmState&>(*this) = {};
    next_pixel = 0; selected_film.reset();
  }
  void collect_meshes() {
    // The selected scene and the parked ones share their meshes with the pool: a mesh that only
    // the pool still holds belongs to none of them.
    std::erase_if(mesh_pool,[](const auto& value) {return value.second.use_count()==1;});
  }
  ~Impl() {
    { std::lock_guard lock(mutex); stopping=true; }
    start.notify_all(); workers.clear();
    if (scene) api.rtcReleaseScene(scene);
    scene=nullptr;scenes.clear();meshes.clear();
    traced_meshes.clear();displacement.meshes.clear();
    mesh_pool.clear();
    if (device) api.rtcReleaseDevice(device);
  }
  void work(unsigned worker=0) {
    auto& contributions=primary_arenas[worker].records;
    auto& receivers=primary_arenas[worker].receivers;
    // Traced instances: diced meshes in place of their base meshes (cpu_displacement.cpp).
    const TransportScene view{mesh_views.data(),traced_instances.data(),source.materials.data(),
        source.lights.data(),unsigned(source.lights.size()),source.environment_low,source.environment_high,
        environments.data(),unsigned(environments.size()),textures.data(),opaque_shadows,source.bounces,&camera,
        source.shader_words.data(),source.shader_pool.data(),source.shader_maps.data(),source.particles.data()};
    const auto intersect=[this,&contributions](RayQuery query) {
      if (!(query.limit>1e-5f)) return Hit{};
      const auto origin=query.origin,direction=query.direction;
      RTCRayHit ray{};
      ray.ray.org_x=origin.x;ray.ray.org_y=origin.y;ray.ray.org_z=origin.z;
      ray.ray.dir_x=direction.x;ray.ray.dir_y=direction.y;ray.ray.dir_z=direction.z;
      ray.ray.tnear=1e-5f;ray.ray.tfar=query.limit;ray.ray.mask=query.visibility_mask;
      if (query.opaque_visibility) {
        RTCOccludedArguments args;rtcInitOccludedArguments(&args);api.rtcOccluded1(scene,&ray.ray,&args);
        return ray.ray.tfar<0 ? Hit{0,0} : Hit{};
      }
      ray.hit.geomID=RTC_INVALID_GEOMETRY_ID;ray.hit.instID[0]=RTC_INVALID_GEOMETRY_ID;
      RTCIntersectArguments args;rtcInitIntersectArguments(&args);
      PrimaryQueryContext context;
      if (query.primary_slot!=~0u) {
        rtcInitRayQueryContext(&context.context);context.state=this;context.records=contributions.data();
        context.count=query.primary_count;context.region=unsigned(source.primary->id.ordinal);
        args.context=&context.context;args.filter=primary_filter;args.flags=RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER;
      }
      api.rtcIntersect1(scene,&ray,&args);
      if (ray.hit.geomID==RTC_INVALID_GEOMETRY_ID) return Hit{};
      return Hit{ray.ray.tfar,ray.hit.primID,instance_index(ray.hit.instID[0],ray.hit.instPrimID[0]),ray.hit.u,ray.hit.v};
    };
    const auto matrix=rendering_to_rec709(source.rendering_space);
    const bool catcher=output==PreviewOutput::catcher;
    const auto primary=source.primary.get();
    const auto arena_limit=unsigned(kPrimaryArenaBytes/std::max(1u,thread_count)/
        (sizeof(PrimaryContribution)+sizeof(PrimaryReceiverContribution)));
    if (primary && contributions.empty()) {contributions.resize(std::min(16u,arena_limit));receivers.resize(contributions.size());}
    // Complete each claimed path; deadline never clips transport or RR survivors.
    while (Clock::now()<deadline) {
      const auto first=next_pixel.fetch_add(8,std::memory_order_relaxed);
      if (first>=active_pixels.size()) break;
      for (auto slot=first;slot<std::min(first+8,active_pixels.size());++slot) {
        const auto index=active_pixels[slot];
        const auto x=unsigned(index%width),y=unsigned(index/width);
        auto& count=film.sample_counts[index];
        auto& sum=film.color[index];
        FilmSample traced;
        Pixel deterministic;
        if (primary) {
          FilmPath path;
          for (;;) {
            path=begin_film_path(camera,index,width,height,count,PreviewOutput::beauty);
            path.stage=FilmStage::primary_crossing;
            path.query.primary_slot=0;
            PrimaryArenaView arena{contributions.data(),receivers.data(),unsigned(contributions.size()),
                unsigned(primary->id.ordinal),primary->prefix_revision};
            while (advance_primary_path(view,path,intersect(path.query),arena)) {}
            if (!path.contribution_overflow || contributions.size()>=arena_limit) break;
            contributions.resize(std::min(arena_limit,unsigned(contributions.size())*2));
            receivers.resize(contributions.size());
          }
          if (path.contribution_overflow) {primary_overflow=true;continue;}
          if (source.retain_primary_transport && replay_complete) replay.back().store(index,
              {contributions.data(),path.contribution_count},{receivers.data(),path.receiver_count});
          Pixel prefix;
          if (primary->prefix && !primary->prefix->pixels.empty()) {
            const auto& texture=*primary->prefix;
            const auto px=std::min(texture.width-1,x*texture.width/width);
            const auto py=std::min(texture.height-1,y*texture.height/height);
            prefix=texture.pixels[std::size_t(py)*texture.width+px];
          }
          const auto resolved=resolve_primary_records(prefix,contributions.data(),path.contribution_count,
              receivers.data(),path.receiver_count,primary->program->blend_space,
              color::rgb_transform(color::rendering_rgb_space(primary->program->rendering_space),color::LinearRgbSpace::rec709),
              color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(primary->program->rendering_space)),
              primary_prefix_pixel(primary->receiver_backdrop.get(),index,width,height));
          traced={resolved.color,{},resolved.guide};deterministic=resolved.artwork;
        } else traced=trace_film(view,camera,x,y,width,height,count,output,intersect);
        const auto& value=traced.color;
        ++count;
        if (sampling.noise_threshold>0)
          observe_sample(moments[index],sampling,sum,value,count,catcher ? &film.receiver[index] : nullptr,&traced.receiver);
        sum.r+=value.r;sum.g+=value.g;sum.b+=value.b;sum.a+=value.a;
        if (primary) {
          auto& artwork=film.artwork[index];
          artwork.r+=deterministic.r;artwork.g+=deterministic.g;artwork.b+=deterministic.b;artwork.a+=deterministic.a;
        }
        if (catcher) {
          auto& receiver=film.receiver[index];
          const auto& incoming=traced.receiver;
          receiver.baseline=pod(v(receiver.baseline)+v(incoming.baseline));
          receiver.with_objects=pod(v(receiver.with_objects)+v(incoming.with_objects));
          receiver.canvas=pod(v(receiver.canvas)+v(incoming.canvas));
          receiver.shaded=pod(v(receiver.shaded)+v(incoming.shaded));
          receiver.weight+=incoming.weight;receiver.alpha+=incoming.alpha;
          display[index]=catcher_display(sum,receiver,count,matrix);
        } else display[index]=display_pixel(sum,count,matrix);
        if (!film.guides.empty()) film.guides[index]=add_guides(film.guides[index],traced.guide);
      }
    }
  }
  void reset(const RayCamera& next,unsigned w,unsigned h,unsigned scale,AdaptiveSampling settings={},bool filter=true) {
    if (!w || !h || !scale) throw std::runtime_error("Invalid CPU film dimensions");
    if (!(settings.noise_threshold>=0 && settings.noise_threshold<=1) || settings.min_samples<2)
      throw std::runtime_error("Invalid adaptive sampling settings");
    const auto next_output=source.primary ? PreviewOutput::beauty : scene_output(source.instances);
    // Accumulation, a display buffer, the active pixel list and optional
    // adaptive/receiver channels; denoised films add guides plus the retained
    // filtered result and display. No canvas-sized AOVs.
    const auto result_stride=sizeof(Pixel)+(filter ? sizeof(DenoiserGuide) : 0)+sizeof(unsigned)+
        (source.primary ? sizeof(Pixel) : 0)+
        (next_output==PreviewOutput::catcher ? sizeof(ReceiverLighting) : 0);
    const std::size_t copies=filter ? 2 : 1;
    const auto bytes=std::size_t(w)*h*(copies*result_stride+copies*sizeof(DisplayPixel)+sizeof(unsigned)+
        (settings.noise_threshold>0 ? sizeof(AdaptiveMoments) : 0));
    if (!reservation) reservation=budget->reserve(RenderAllocation::films,bytes);
    else reservation->resize(std::max(bytes,reservation->bytes));
    replay.clear();replay_complete=true;resolved_prefix=source.primary;
    // Release previous dimensions/channels before allocating the replacement.
    film={};filtered_result={};
    std::vector<AdaptiveMoments>().swap(moments);
    std::vector<unsigned>().swap(active_pixels);
    std::vector<DisplayPixel>().swap(display);std::vector<DisplayPixel>().swap(filtered_display);
    reservation->resize(bytes);
    camera=next;width=w;height=h;sample=0;divisor=scale;next_pixel=0;denoised_valid=false;
    output=next_output;
    film.rendering_space=source.rendering_space;
    film.color.assign(std::size_t(w)*h,{});
    film.artwork.assign(source.primary ? film.color.size() : 0,{});
    primary_overflow=false;
    denoise=filter;
    film.guides.assign(filter ? film.color.size() : 0,{});
    film.receiver.assign(output==PreviewOutput::catcher ? film.color.size() : 0,{});
    film.sample_counts.assign(film.color.size(),0);
    sampling=settings;moments.assign(sampling.noise_threshold>0 ? film.color.size() : 0,{});
    active_pixels.reserve(film.color.size());prepared_sample=false;pixel_samples=0;
    display.resize(film.color.size());
    // Displacement (SG-007): a restarted film dices for its camera, or keeps the current dicing
    // while a new one is planned (refresh_displacement swaps it in later).
    dice_cpu_displacement(*this,device,budget,camera,width*divisor,height*divisor,false);
  }
  bool batch(double budget_ms) {
    if (film.color.empty()) throw std::runtime_error("CPU film has not been reset");
    const auto began=Clock::now();
    // A film's first sample traces the dicing for its camera (SG-007; nothing has accumulated).
    if (!prepared_sample && !sample) dice_cpu_displacement(*this,device,budget,camera,width*divisor,height*divisor,false);
    if (!prepared_sample) {
      if (source.primary && source.retain_primary_transport && replay_complete) {
        const auto bytes=primary_replay_bytes(width*height,primary_slots);
        if (bytes>kFilmReplayBytes/(replay.size()+1)) {replay.clear();replay_complete=false;}
        else try {replay.emplace_back(width*height,primary_slots,budget);}
        catch (const RenderBudgetExceeded&) {replay.clear();replay_complete=false;}
      }
      active_pixels.clear();
      for (unsigned n=0;n<film.color.size();++n)
        if (sampling.noise_threshold<=0 || sampling_active(moments.data(),n,width,height)) active_pixels.push_back(n);
      prepared_sample=true;
    }
    denoised_valid=false;
    {
      std::lock_guard lock(mutex);
      deadline=began+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double,std::milli>(budget_ms));
      running=unsigned(workers.size());++generation;
    }
    start.notify_all();
    work(); // The scheduler is part of the budget, not an extra rendering thread.
    { std::unique_lock lock(mutex);done.wait(lock,[this] {return running==0;}); }
    if (primary_overflow) throw std::runtime_error("One pixel/sample exceeds the CPU 3D contribution budget; simplify overlapping objects");
    elapsed=std::chrono::duration<double,std::milli>(Clock::now()-began).count();
    if (next_pixel>=active_pixels.size()) {
      ++sample;next_pixel=0;prepared_sample=false;pixel_samples+=active_pixels.size();return true;
    }
    return false;
  }
};
CpuRenderer::CpuRenderer(const Scene& scene) : impl_(std::make_unique<Impl>()) {
  auto& i=*impl_;
  if (scene.budget) i.budget=scene.budget;
  i.acceleration_reservation=i.budget->reserve(RenderAllocation::scenes,0);
  // Embree builds and our transport team run sequentially, with the same cap.
  const auto config="threads="+std::to_string(i.thread_count);
  i.device=i.api.rtcNewDevice(config.c_str());
  if (!i.device) throw std::runtime_error("Cannot create Embree CPU device");
  if (!i.api.rtcGetDeviceProperty(i.device,RTC_DEVICE_PROPERTY_RAY_MASK_SUPPORTED))
    throw std::runtime_error("Embree CPU runtime must support ray masks");
  i.api.rtcSetDeviceMemoryMonitorFunction(i.device,[](void* user,ssize_t bytes,bool) {
    auto& state=*static_cast<Impl*>(user);
    std::lock_guard lock(state.allocation_mutex);
    const auto current=state.acceleration_bytes.load();
    const auto next=bytes>=0 ? current+std::size_t(bytes) : current-std::size_t(-bytes);
    try {state.acceleration_reservation->resize(next);} catch (...) {return false;}
    state.acceleration_bytes=next;return true;
  },&i);
  update_scene(scene);
  i.primary_arenas.resize(i.thread_count);
  for (unsigned n=1;n<i.thread_count;++n) i.workers.emplace_back([&i,n] {
    unsigned observed=0;
    for (;;) {
      { std::unique_lock lock(i.mutex);
        i.start.wait(lock,[&] {return i.stopping || i.generation!=observed;});
        if (i.stopping) return;
        observed=i.generation;
      }
      i.work(n);
      { std::lock_guard lock(i.mutex);if (--i.running==0) i.done.notify_one(); }
    }
  });
}
CpuRenderer::~CpuRenderer() = default;
void CpuRenderer::update_scene(const Scene& source) {
  validate_scene(source);
  auto& i=*impl_;if (source.budget) i.budget=source.budget;
  if (source.primary && !i.arena_reservation) {
    i.arena_reservation=i.budget->reserve(RenderAllocation::shared,kPrimaryArenaBytes);
    i.primary_arenas.resize(i.thread_count);
    const auto capacity=kPrimaryArenaBytes/i.thread_count/(sizeof(PrimaryContribution)+sizeof(PrimaryReceiverContribution));
    for (auto& arena:i.primary_arenas) {arena.records.reserve(capacity);arena.receivers.reserve(capacity);}
  }
  const auto bindings=source.instances.size()*sizeof(Instance)+source.materials.size()*sizeof(Material)+
      source.lights.size()*sizeof(AreaLight)+source.meshes.size()*(sizeof(MeshView)+sizeof(std::shared_ptr<CpuMesh>))+
      source.textures.size()*(sizeof(TextureView)+sizeof(std::shared_ptr<const CanvasTexture>))+
      source.environments.size()*(sizeof(EnvironmentView)+sizeof(Environment));
  if (!i.binding_reservation) i.binding_reservation=i.budget->reserve(RenderAllocation::scenes,bindings);
  else i.binding_reservation->resize(std::max(bindings,i.binding_reservation->bytes));
  i.rebuilt=0;i.opaque_shadows=opaque_shadow_scene(source);
  bool reordered=false;
  // Where each shared mesh sits in the previous scene (its first place, if it has several).
  std::unordered_map<const Mesh*,std::size_t> previous;
  previous.reserve(i.meshes.size());
  for (std::size_t n=0;n<i.meshes.size();++n)
    if (i.meshes[n]) previous.emplace(i.meshes[n]->source.get(),n);
  std::vector<std::shared_ptr<CpuMesh>> meshes;
  meshes.reserve(source.meshes.size());
  for (const auto& source_mesh:source.meshes) {
    // Matched by the shared mesh: instances (clones) of one mesh share its BVH.
    if (const auto found=previous.find(source_mesh.get());found!=previous.end()) {
      reordered|=found->second!=meshes.size();
      meshes.push_back(i.meshes[found->second]);continue;
    }
    if (const auto cached=i.mesh_pool.find(source_mesh.get()); cached!=i.mesh_pool.end()) {
      reordered=true;meshes.push_back(cached->second);continue;
    }
    auto mesh=std::make_shared<CpuMesh>();mesh->source=source_mesh;mesh->scene=i.api.rtcNewScene(i.device);
    i.api.rtcSetSceneFlags(mesh->scene,RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);
    const auto geometry=i.api.rtcNewGeometry(i.device,RTC_GEOMETRY_TYPE_TRIANGLE);
    // Embree masks both the instance and its mesh. Shared triangles admit every
    // ray class; each instance selects its participation below.
    i.api.rtcSetGeometryMask(geometry,kVisibilityBoth | kVisibilityBaseline);
    // Embree may load 16 bytes for the final float3. Its owned allocation supplies
    // the required tail padding; a tightly sized vector<Vec3> does not.
    auto* vertices=static_cast<Vec3*>(i.api.rtcSetNewGeometryBuffer(geometry,RTC_BUFFER_TYPE_VERTEX,0,
        RTC_FORMAT_FLOAT3,sizeof(Vec3),mesh->source->vertices.size()));
    if (!vertices) {
      i.api.rtcReleaseGeometry(geometry);
      throw std::runtime_error("Cannot allocate Embree vertex buffer");
    }
    std::copy(mesh->source->vertices.begin(),mesh->source->vertices.end(),vertices);
    i.api.rtcSetSharedGeometryBuffer(geometry,RTC_BUFFER_TYPE_INDEX,0,RTC_FORMAT_UINT3,
        mesh->source->triangles.data(),0,sizeof(Triangle),mesh->source->triangles.size());
    i.api.rtcCommitGeometry(geometry);i.api.rtcAttachGeometry(mesh->scene,geometry);
    i.api.rtcReleaseGeometry(geometry);i.api.rtcCommitScene(mesh->scene);
    i.mesh_pool[source_mesh.get()]=mesh;meshes.push_back(std::move(mesh));++i.rebuilt;
  }
  const bool meshes_changed=i.rebuilt || reordered || i.meshes.size()!=meshes.size();
  // Bevel probe hierarchies (bevel_bvh.hpp), built once per shared mesh a Bevel node shades.
  const auto bevelled=bevel_meshes(source);
  for (std::size_t n=0;n<meshes.size();++n)
    if (bevelled[n] && !meshes[n]->bevel) meshes[n]->bevel=build_bevel_bvh(*meshes[n]->source);
  // Wireframe hidden edges (wireframe_edges.hpp), derived once per shared mesh a Wireframe shades.
  const auto wired=wireframe_meshes(source);
  for (std::size_t n=0;n<meshes.size();++n)
    if (wired[n] && meshes[n]->hidden_edges.empty()) meshes[n]->hidden_edges=wire_hidden_edges(*meshes[n]->source);
  i.meshes=std::move(meshes);
  i.environments.clear();i.textures.clear();
  for (const auto& environment:source.environments) i.environments.push_back(environment_view(environment));
  // GPU-only presenter artwork without a host copy is not traced on the CPU: a
  // transparent texel makes its plane invisible to every ray.
  static const Pixel transparent{};
  for (const auto& texture:source.textures)
    i.textures.push_back(texture->pixels.empty() && texture->source_pixels.empty() ? TextureView{&transparent,1,1} : texture_view(*texture));
  // Displacement (SG-007): match the diced meshes and redisplace value edits, then bind the
  // instances with diced meshes in place of their base meshes. The top-level scene is rebuilt
  // when meshes, instances, traversal masks (a material edit can make an emitter) or a diced
  // structure changed.
  const bool refitted=update_cpu_displacement(i,source);
  i.source=source;i.source.meshes.clear();
  i.primary_slots=primary_record_slots(source.instances);
  bind_cpu_instances(i,i.device,meshes_changed || refitted);
  i.collect_meshes();
  i.sample=0;i.next_pixel=0;i.denoised_valid=false;
  if (i.api.rtcGetDeviceError(i.device)!=RTC_ERROR_NONE) throw std::runtime_error("Embree acceleration build failed");
}
void CpuRenderer::reset(const RayCamera& camera,unsigned width,unsigned height,unsigned divisor,AdaptiveSampling sampling,
    bool denoise) {
  impl_->reset(camera,width,height,divisor,sampling,denoise);
}
void CpuRenderer::select_scene(const RenderSceneKey& key, const Scene& scene) {
  auto& i=*impl_;
  if (i.selected_scene==key && i.source.primary==scene.primary) return;
  i.park_film();
  if (i.selected_scene) i.scenes.insert_or_assign(*i.selected_scene,std::move(static_cast<CpuSceneState&>(i)));
  i.selected_scene.reset();
  static_cast<CpuSceneState&>(i)={};
  if (const auto found=i.scenes.find(key);found!=i.scenes.end()) {
    static_cast<CpuSceneState&>(i)=std::move(found->second);i.scenes.erase(found);
  }
  update_scene(scene);i.selected_scene=key;
  i.collect_meshes();
}
void CpuRenderer::select_film(const RenderFilmKey& key, const RayCamera& camera,
    unsigned width, unsigned height, unsigned divisor, AdaptiveSampling sampling, bool denoise) {
  auto& i=*impl_;
  if (i.selected_scene!=key.scene) throw std::invalid_argument("CPU film belongs to an unselected scene");
  if (i.selected_film==key && i.resolved_prefix==i.source.primary && i.sampling==sampling && i.denoise==denoise) return;
  i.park_film();
  auto found=i.films.find(key);
  if (found!=i.films.end() && found->second.denoise!=denoise) {i.films.erase(found);found=i.films.end();}
  if (found==i.films.end()) i.reset(camera,width,height,divisor,sampling,denoise);
  else {
    if (found->second.width!=width || found->second.height!=height || found->second.divisor!=divisor) throw std::invalid_argument("CPU film mapping requires a new epoch");
    static_cast<CpuFilmState&>(i)=std::move(found->second);i.films.erase(found);
    i.next_pixel=i.saved_next_pixel;
  }
  i.selected_film=key;
  if (i.source.primary && !i.replay_complete &&
      (i.resolved_prefix!=i.source.primary || i.sampling!=sampling)) {
    i.reset(camera,width,height,divisor,sampling,denoise);
    return;
  }
  const bool policy_changed=i.sampling!=sampling;
  if (policy_changed) {
    const auto count=sampling.noise_threshold>0 ? std::size_t(width)*height : 0;
    const auto bytes=i.reservation->bytes-i.moments.capacity()*sizeof(AdaptiveMoments)+count*sizeof(AdaptiveMoments);
    i.reservation->resize(std::max(bytes,i.reservation->bytes));
    std::vector<AdaptiveMoments>().swap(i.moments);i.reservation->resize(bytes);
    i.moments.assign(count,{});i.sampling=sampling;
  }
  if (i.source.primary && (i.resolved_prefix!=i.source.primary || policy_changed)) {
    i.resolve_prefix(*i.source.primary);i.resolved_prefix=i.source.primary;
  }
}
void CpuRenderer::release_film(const RenderFilmKey& key) {
  auto& i=*impl_;
  const auto released=key;
  if (i.selected_film==key) {i.selected_film.reset();static_cast<CpuFilmState&>(i)={};i.next_pixel=0;}
  i.films.erase(released);
}
void CpuRenderer::release_scene(const RenderSceneKey& key) {
  auto& i=*impl_;
  if (i.selected_film && i.selected_film->scene==key) release_film(*i.selected_film);
  std::erase_if(i.films,[&](const auto& value) {return value.first.scene==key;});
  i.scenes.erase(key);
  if (i.selected_scene==key) {i.selected_scene.reset();static_cast<CpuSceneState&>(i)={};}
  i.collect_meshes();
}
bool CpuRenderer::batch(double budget_ms) { return impl_->batch(budget_ms); }
unsigned CpuRenderer::samples() const { return impl_->sample; }
SamplingProgress CpuRenderer::sampling_progress() const {
  const auto& i=*impl_;
  return {unsigned(i.active_pixels.size()),i.film.color.empty() ? 0 : double(i.pixel_samples)/i.film.color.size()};
}
unsigned CpuRenderer::threads() const { return impl_->thread_count; }
unsigned CpuRenderer::rebuilt_meshes() const { return impl_->rebuilt; }
void displace_micro_vertices(const MicroDisplacement& job) {
  // Interleaved over the hardware threads: neighbouring micro-vertices cost about the same.
  const auto count=job.vertex_count;
  const unsigned threads=std::max(1u,std::min(std::thread::hardware_concurrency(),count/256u+1u));
  std::vector<std::jthread> team;
  team.reserve(threads);
  for (unsigned worker=0;worker<threads;++worker) {
    team.emplace_back([&job,count,threads,worker] {
      for (std::uint32_t index=worker;index<count;index+=threads) displace_micro_vertex(job,index);
    });
  }
}
bool CpuRenderer::refresh_displacement(bool wait) {
  auto& i=*impl_;
  return dice_cpu_displacement(i,i.device,i.budget,i.camera,i.width*i.divisor,i.height*i.divisor,wait);
}
DicingState CpuRenderer::dicing_state() const {
  auto state=DicingState::none;
  for (const auto& diced:impl_->displacement.meshes) {
    if (dicing_ready(diced->pending)) return DicingState::ready;
    if (diced->pending.valid()) state=DicingState::planning;
  }
  return state;
}
std::string CpuRenderer::displacement_note() const { return cpu_displacement_note(*impl_); }
double CpuRenderer::batch_ms() const { return impl_->elapsed; }
std::span<const DisplayPixel> CpuRenderer::display() const { return impl_->display; }
std::size_t CpuRenderer::allocated_bytes() const {
  const auto& i=*impl_;
  auto bytes=i.acceleration_bytes.load()+i.bytes();
  for (const auto& mesh:i.meshes) bytes+=mesh->source->vertices.capacity()*sizeof(Vec3)+
      mesh->source->triangles.capacity()*sizeof(Triangle)+mesh->source->normals.capacity()*sizeof(Vec3)+
      mesh->source->normal_triangles.capacity()*sizeof(Triangle)+mesh->source->surface.capacity()*sizeof(SurfaceVertex)+
      (mesh->bevel ? mesh->bevel->nodes.capacity()*sizeof(BevelNode)+mesh->bevel->triangles.capacity()*sizeof(std::uint32_t) : 0)+
      mesh->hidden_edges.capacity();
  for (const auto& texture:i.source.textures) bytes+=texture->pixels.capacity()*sizeof(Pixel)+texture->source_pixels.capacity()*sizeof(SourcePixel);
  for (const auto& environment:i.source.environments) if (environment.map)
    bytes+=environment.map->pixels.capacity()*sizeof(Vec3)+environment.map->sampling.capacity()*sizeof(EnvironmentAlias);
  for (const auto& arena:i.primary_arenas) bytes+=arena.records.capacity()*sizeof(PrimaryContribution)+arena.receivers.capacity()*sizeof(PrimaryReceiverContribution);
  if (i.denoiser) bytes+=i.denoiser->allocated_bytes();
  for (const auto& [key, state]:i.films) { (void)key; bytes+=state.bytes(); }
  return bytes;
}
std::optional<double> CpuRenderer::denoise(const DenoiseProgress& progress) {
  auto& i=*impl_;
  if (!i.sample || i.next_pixel!=0)
    throw std::runtime_error("CPU denoising requires completed samples");
  if (!i.denoise) throw std::runtime_error("This film was started without denoising");
  i.denoised_valid=false;
  const auto started=Clock::now();
  if (progress && !progress(0)) return std::nullopt;
  // Transport helpers are asleep: OIDN uses the same whole-machine thread cap.
  if (!i.denoiser) i.denoiser=std::make_unique<CpuDenoiser>(i.thread_count,i.budget);
  if (!i.denoiser->filter(i.film,i.sample,i.width,i.height,progress)) return std::nullopt;
  const auto& filtered=i.denoiser->result();
  const auto matrix=rendering_to_rec709(i.source.rendering_space);
  i.filtered_display.resize(filtered.color.size());
  for (std::size_t n=0;n<filtered.color.size();++n) {
    if (n%4096==0 && progress && !progress(1)) return std::nullopt;
    i.filtered_display[n]=filtered.receiver.empty() ? display_pixel(filtered.color[n],1,matrix) :
        catcher_display(filtered.color[n],filtered.receiver[n],filtered.receiver[n].baseline,
                        filtered.receiver[n].with_objects,matrix);
  }
  i.display.swap(i.filtered_display); // Cancellation never exposes partially filtered pixels.
  i.filtered_result=filtered;
  i.denoised_valid=true;
  return std::chrono::duration<double,std::milli>(Clock::now()-started).count();
}
RenderResult CpuRenderer::download_denoised() const {
  if (!impl_->denoised_valid) throw std::runtime_error("No completed CPU denoised film for the current samples");
  return impl_->filtered_result;
}
unsigned CpuRenderer::denoiser_threads() const {return impl_->denoiser ? impl_->denoiser->threads() : 0;}
RenderResult CpuRenderer::download() const {
  const auto& i=*impl_;
  if (!i.sample || i.next_pixel!=0) throw std::runtime_error("CPU download requires a completed sample boundary");
  auto result=i.film;
  for (std::size_t n=0;n<result.color.size();++n) {
    auto& p=result.color[n];const auto samples=float(result.sample_counts[n]);
    p.r/=samples;p.g/=samples;p.b/=samples;p.a/=samples;
    if (!result.artwork.empty()) {
      auto& artwork=result.artwork[n];
      artwork.r/=samples;artwork.g/=samples;artwork.b/=samples;artwork.a/=samples;
    }
    if (!result.guides.empty()) result.guides[n]=average_guide(result.guides[n],result.sample_counts[n]);
    if (!result.receiver.empty()) result.receiver[n]=average_receiver(result.receiver[n],result.sample_counts[n]);
  }
  return result;
}
RenderResult CpuRenderer::render(const RayCamera& camera,unsigned width,unsigned height,unsigned samples) const {
  if (!samples) throw std::runtime_error("Invalid reference samples");
  impl_->reset(camera,width,height,1);
  while (impl_->sample<samples) impl_->batch(1000);
  return download();
}
// The Bevel node's path-traced normal at a hit (bevel_bvh.hpp, shader_bevel_probe.hpp).
core::shader::ShaderValue test::probe_bevel(const Scene& scene, Hit hit, float radius, std::uint32_t samples,
                                            std::uint32_t sample) {
  std::vector<std::shared_ptr<const BevelBvh>> hierarchies;
  std::vector<MeshView> meshes;
  for (const auto& m : scene.meshes) {
    hierarchies.push_back(build_bevel_bvh(*m));
    const MeshView view{m->vertices.data(), m->triangles.data(), m->normals.empty() ? nullptr : m->normals.data(),
                        m->normal_triangles.empty() ? nullptr : m->normal_triangles.data(),
                        m->surface.empty() ? nullptr : m->surface.data()};
    meshes.push_back(with_bevel(view, hierarchies.back().get()));
  }
  TransportScene view{};
  view.meshes = meshes.data();
  view.instances = scene.instances.data();
  view.materials = scene.materials.data();
  const auto& instance = scene.instances[hit.instance];
  const auto& mesh = *scene.meshes[instance.mesh];
  const auto triangle = mesh.triangles[hit.triangle];
  // The shading normal the surface segment reads (SG_INPUT_NORMAL).
  ProgramPoint point;
  point.local = (1.f - hit.u - hit.v) * v(mesh.vertices[triangle.a]) + hit.u * v(mesh.vertices[triangle.b]) +
                hit.v * v(mesh.vertices[triangle.c]);
  point.normal_local = glm::cross(v(mesh.vertices[triangle.b]) - v(mesh.vertices[triangle.a]),
                                  v(mesh.vertices[triangle.c]) - v(mesh.vertices[triangle.a]));
  if (!mesh.normals.empty()) {
    const auto normals = mesh.normal_triangles.empty() ? triangle : mesh.normal_triangles[hit.triangle];
    point.normal_local = (1.f - hit.u - hit.v) * v(mesh.normals[normals.a]) + hit.u * v(mesh.normals[normals.b]) +
                         hit.v * v(mesh.normals[normals.c]);
  }
  const auto inputs = program_point_inputs(instance, point, glm::vec3(0), scene.materials[instance.material],
                                           1u << SG_INPUT_NORMAL, program_static_uv_transform(scene.materials[instance.material]));
  const PathSamples path{sample, 0x2545f491u, 0};
  return program_bevel(view, hit, path, inputs.normal, radius, samples);
}
test::SourceMappingProbe test::probe_source_mapping(const Scene& scene,const RayCamera& camera,Hit hit,float footprint) {
  std::vector<MeshView> meshes;std::vector<TextureView> textures;
  for(const auto& m:scene.meshes)meshes.push_back({m->vertices.data(),m->triangles.data(),
      m->normals.empty()?nullptr:m->normals.data(),m->normal_triangles.empty()?nullptr:m->normal_triangles.data(),
      m->surface.empty()?nullptr:m->surface.data()});
  for(const auto& t:scene.textures)textures.push_back(texture_view(*t));
  const TransportScene view{meshes.data(),scene.instances.data(),scene.materials.data(),scene.lights.data(),
      unsigned(scene.lights.size()),scene.environment_low,scene.environment_high,nullptr,0,textures.data(),false,scene.bounces,&camera,
      scene.shader_words.data(),scene.shader_pool.data(),scene.shader_maps.data(),scene.particles.data()};
  const auto normal=hit_normal(view,hit);
  // A Material graph carries the tag's mapping and Field on its UV inputs (program_mapping) and
  // its textures in the program's table; other solids keep their fixed maps.
  const auto& material=scene.materials[scene.instances[hit.instance].material];
  const bool program=material.program!=~0u;
  const auto& mapping=program?material.program_mapping:material.base_map;
  const auto& local=program?material.program_mapping:material.normal_map;
  const auto& sampled=program && material.program_map_count?scene.shader_maps[material.program_maps]:material.normal_map;
  const auto field=source_field_uv(view,hit,mapping);
  return {hit_material(view,hit),pod(source_normal(view,hit,normal,0)),hit_coverage(view,hit,-normal),
      field.x,field.y,source_local_mapping(view,hit,local),source_sample(view,hit,sampled,footprint).r};
}
test::ReceiverClassificationProbe test::probe_receiver_classification(Scene scene) {
  ReceiverClassificationProbe result;
  const auto& quad=*scene.meshes[0];
  const MeshView mesh{quad.vertices.data(),quad.triangles.data()};
  const TransportScene view{&mesh,scene.instances.data(),scene.materials.data(),scene.lights.data(),
      unsigned(scene.lights.size()),scene.environment_low,scene.environment_high,nullptr,0,nullptr,false,scene.bounces,nullptr};
  const CameraRay ray{{},0,0,2,{}, {0,1,0},{0,-1,0}};
  auto camera=begin_transport(ray,kVisibilityCamera);
  result.camera_holdout=advance_transport(view,camera,{.5f,0,3,.25f,.25f}) && !camera.covered &&
      camera.query.visibility_mask==kVisibilityCamera && camera.query.limit<2;
  if (!result.camera_holdout) return result;
  auto camera_surface=begin_transport(ray,kVisibilityCamera);
  result.camera_ao=advance_transport(view,camera_surface,{1,0,0,.25f,.25f}) &&
      camera_surface.stage==TransportStage::ao_wait && camera_surface.query.visibility_mask==kVisibilityPhysical &&
      camera_surface.visibility_mask==kVisibilityCamera;
  if (!result.camera_ao) return result;
  auto physical=begin_transport(ray,kVisibilityPhysical);
  scene.materials[3].opacity=1;
  result.physical_artwork=advance_transport(view,physical,{.5f,0,3,.25f,.25f}) && physical.covered && physical.bounce==0 &&
      physical.stage==TransportStage::ao_wait && physical.query.visibility_mask==kVisibilityPhysical;
  if (!result.physical_artwork) return result;
  FilmPath path;
  path.receiver=true;path.front=1;path.transmittance=.5f;path.behind_color={.5f,0,0};path.shadows_on_transparent=true;
  path.receiver_ray=ray;path.receiver_hit={0,0,0,.25f,.25f};
  Hit hit;
  result.receiver_start=begin_receiver(path,hit) && path.transport.bounce==0 &&
      path.transport.query.visibility_mask==kVisibilityPhysical;
  if (!result.receiver_start) return result;
  bool objects_ao=false,baseline_ao=false,shadow=false,scattered=false;
  for (unsigned step=0;step<32 && advance_film_path(view,path,hit);++step) {
    result.physical_queries&=path.query.visibility_mask==kVisibilityPhysical;
    const auto stage=path.transport.stage;
    if (stage==TransportStage::ao_wait) {
      result.first_vertex_ao&=path.transport.bounce==0;
      objects_ao|=path.stage==FilmStage::objects;baseline_ao|=path.stage==FilmStage::baseline;
    }
    shadow|=stage==TransportStage::shadow_wait;
    scattered|=stage==TransportStage::surface && path.transport.bounce>0;
    if (path.stage==FilmStage::baseline && stage==TransportStage::ao_wait) {
      const auto query=path.query;
      constexpr float distance=.25f,skipped=distance+1e-4f;
      result.baseline_filter=advance_film_path(view,path,{distance,0,1,.25f,.25f}) &&
          path.stage==FilmStage::baseline && path.transport.stage==TransportStage::ao_wait &&
          glm::abs(path.filtered_distance-skipped)<1e-6f && glm::abs(path.query.limit-(query.limit-skipped))<1e-6f &&
          glm::length(v(path.query.origin)-(v(query.origin)+v(query.direction)*skipped))<1e-6f &&
          v(path.query.direction)==v(query.direction) && path.query.opaque_visibility==query.opaque_visibility &&
          path.query.visibility_mask==query.visibility_mask && path.transport.query.limit==query.limit &&
          v(path.transport.query.origin)==v(query.origin) && path.transport.visibility_mask==kVisibilityPhysical;
      result.physical_queries&=path.query.visibility_mask==kVisibilityPhysical;
      if (!result.baseline_filter) return result;
      // The retained receiver hit is relative to the advanced query. AO must see
      // its distance from the original ray, including the skipped object's segment.
      result.baseline_resume=advance_film_path(view,path,{distance,0,0,.25f,.25f}) &&
          path.stage==FilmStage::baseline && path.transport.stage!=TransportStage::ao_wait &&
          path.filtered_distance==0 && glm::abs(path.transport.ao_distance-(skipped+distance+1e-4f))<1e-6f &&
          glm::abs(path.transport.ao-(skipped+distance))<1e-6f;
      result.physical_queries&=path.query.visibility_mask==kVisibilityPhysical;
      if (!result.baseline_resume) return result;
    }
    hit={};
  }
  result.complete=objects_ao && baseline_ao && shadow && scattered && path.stage==FilmStage::done;
  return result;
}
} // namespace vecto::solid
