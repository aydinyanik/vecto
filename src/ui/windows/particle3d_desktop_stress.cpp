#include "vecto/platform/environment.hpp"
#include "particle3d_desktop_stress.hpp"
#ifdef __linux__
#pragma push_macro("slots")
#undef slots
#include "renderer/linux/particles_3d_tiles.hpp"
#pragma pop_macro("slots")
#include "renderer/skia_output.hpp"
#include "renderer/skia_render_caches.hpp"
#include "renderer/skia_scene_draw.hpp"
#include "renderer/particles_3d_draw.hpp"
#include "evaluation/particles_3d_shape_source.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/base_paint.hpp"
#include "vecto/core/document_intents.hpp"
#include "renderer/composition_presenter_types.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkPixmap.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#endif
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <stdexcept>

namespace vecto_desktop {
namespace {
#ifdef __linux__
using namespace vecto::core;
using namespace vecto::renderer;
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point begin){return std::chrono::duration<double,std::milli>(Clock::now()-begin).count();}
constexpr unsigned warmups=5;
// VECTO_PARTICLE3D_SHAPE_SAMPLES lengthens the shape benchmark for stack sampling.
const unsigned samples=[]{const char* v=std::getenv("VECTO_PARTICLE3D_SHAPE_SAMPLES");return v?unsigned(std::max(1,std::atoi(v))):30U;}();
struct Workload final {const char* name;unsigned count;double diameter,opacity;bool dense,curl,add;};
// Particle Type and, for Sprite, the artwork it draws (VECTO_PARTICLE3D_SHAPE_BENCH).
struct LookShape final {Particle3DShape shape{Particle3DShape::glow};std::shared_ptr<const Particle3DSprite> sprite{};};
// Particle shadows (particles-3d.md 8.6, VECTO_PARTICLE3D_SHADOW_BENCH): lit by three Area Lights
// in a 3D Layer, without shadows or casting into and reading the layer's grid at High quality.
enum class ShadowCase {none, lit, cast, shadowed};
// An Area Light at `at` facing the sphere's centre.
Layer3DFrameLight light_toward_centre(std::array<double,3> at) {
  const double size=std::hypot(at[0],at[1],at[2]);
  const std::array axis{-at[0]/size,-at[1]/size,-at[2]/size};
  const double side=std::hypot(axis[0],axis[2]);
  const std::array u{axis[2]/side,0.,-axis[0]/side};
  const std::array v{axis[1]*u[2]-axis[2]*u[1],axis[2]*u[0]-axis[0]*u[2],axis[0]*u[1]-axis[1]*u[0]};
  Layer3DFrameLight light;light.owner=make_uuid_v7();light.width=light.height=200;light.flux={2000,2000,2000};
  light.world_from_local=SpatialMatrix{{u[0],v[0],axis[0],at[0], u[1],v[1],axis[1],at[1], u[2],v[2],axis[2],at[2], 0,0,0,1}};
  return light;
}
std::shared_ptr<Particle3DFrame> fixture(const Workload& work,const LookShape& shape,ShadowCase shadows=ShadowCase::none) {
  auto frame=std::make_shared<Particle3DFrame>();
  frame->owner=make_uuid_v7();frame->artboard=make_uuid_v7();
  frame->emitters={make_uuid_v7()};frame->groups={frame->owner};frame->capacity=work.count;
  frame->camera.width=1920;frame->camera.height=1080;frame->camera.clip_depth=false;
  frame->camera.lens.projection=CameraProjection::orthographic;frame->camera.lens.orthographic_height=1080;
  frame->camera.lens.horizontal_aperture=16;frame->camera.lens.vertical_aperture=9;
  Particle3DRun run;run.increment[0]=work.count;run.interval=1./(60*double(work.count));
  run.lifetime=600;run.radius=work.dense?0:500;run.seed=173;
  run.shape=work.dense?Particle3DEmitterShape::point:Particle3DEmitterShape::sphere;
  run.artboard_from_emitter.m[0]=1.8;
  if(work.dense){run.artboard_from_emitter.m[3]=8;run.artboard_from_emitter.m[7]=12;}
  frame->runs={run};
  Particle3DLook look;look.size=work.diameter;look.opacity=work.opacity;look.shape=shape.shape;if(shape.sprite)look.sprites.push_back({shape.sprite});
  look.color={1,.5,.25,1,ColorSpace::linear_srgb};
  look.blend=work.add?Particle3DBlend::add:Particle3DBlend::normal;
  if(shadows!=ShadowCase::none) {
    look.light_response=1;look.cast_shadows=shadows!=ShadowCase::lit;look.receive_shadows=shadows==ShadowCase::shadowed;
    frame->lit=true;frame->shadow_columns=256;
    frame->lights={light_toward_centre({-1500,-900,-1200}),light_toward_centre({1400,-700,-900}),light_toward_centre({0,-1600,800})};
  }
  frame->looks={look};return frame;
}
Particle3DForceTick tick(const Workload& work,unsigned index) {
  Particle3DForceTick result;result.start=double(index)/60;result.end=double(index+1)/60;
  if(work.curl) {
    Particle3DForce curl;curl.parameters={5,0,10000,1};curl.vector[3]=1;
    curl.radial[1]=100;curl.noise={1,0,0,1};curl.signal={1,2,.5};curl.noise_seed=173;
    curl.evolution={0,0,1,100};curl.domain_x={.01,0,0,0};curl.domain_y={0,-.01,0,0};curl.domain_z={0,0,.01,0};
    Particle3DForce drag;drag.parameters={3,.5,10000,1};result.forces={curl,drag};
  }
  return result;
}
QJsonArray array(const std::vector<double>& values){QJsonArray result;for(auto v:values)result.append(v);return result;}
double p95(std::vector<double> values){std::sort(values.begin(),values.end());return values.at(std::size_t(std::ceil(.95*double(values.size())))-1);}
using Pixels=std::vector<std::array<float,4>>;
QJsonObject measure(OutputRenderer& renderer,const Workload& work,particles3d::RenderPath path,Pixels& pixels,
    const LookShape& shape={},ShadowCase shadows=ShadowCase::none) {
  auto initial=fixture(work,shape,shadows);RenderCaches caches;auto& cache=caches.get<particles3d::Cache>();cache.render_path=path;
  auto surface=renderer.layer_surface(1920,1080);if(!surface)throw std::runtime_error("Missing native output surface");
  auto* context=GrAsDirectContext(surface->recordingContext());const RenderCacheScope scope(caches,context);
  const auto gpu=find_vulkan_devices(*context);if(!gpu)throw std::runtime_error("Missing Vulkan device");
  VkPhysicalDeviceProperties device{};vkGetPhysicalDeviceProperties(gpu->physical,&device);
  QJsonObject result{{"name",work.name},{"path",path==particles3d::RenderPath::tiled?"tiled":"sorted_quads"},
    {"device",device.deviceName},{"particles",int(work.count)},{"width",1920},{"height",1080},{"shape",QString::fromUtf8(kParticle3DShapes[std::size_t(shape.shape)].data(),
      qsizetype(kParticle3DShapes[std::size_t(shape.shape)].size()))},
    {"diameter_px",work.diameter},{"opacity",work.opacity},{"blend",work.add?"Add":"Normal"},
    {"distribution",work.dense?"one tile, fixed centre":"volume Sphere radius 500, x scale 1.8"},
    {"operators",work.curl?"Curl Perlin 2 octaves + Drag 0.5/s":"none"},
    {"substeps",1},{"steady_births_per_second",0},{"steady_deaths_per_second",0},
    {"initial_births",int(work.count)},{"output_samples",1},{"warmups",int(warmups)},
    {"requested_samples",int(samples)},{"status","incomplete"}};
  if(const auto plan=particles3d::tile_plan(*initial,work.count,1920,1080)) {
    result["conservative_tile_pairs"]=double(plan->pairs);result["conservative_tile_scratch_bytes"]=double(plan->bytes());
  }
  std::vector<double> frames,draws,sim,render,waits,output_waits;unsigned fence_waits=0,max_checkpoints=0;
  auto frame=initial;
  for(unsigned i=0;i<warmups+samples;++i) {
    frame=std::make_shared<Particle3DFrame>(*frame);frame->force_ticks.push_back(tick(work,i));
    frame->completed_ticks=i+1;frame->seconds=double(i+1)/60;
    cache.qualification_counter_snapshot=i==warmups-1;
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);SceneDrawMetrics metrics;
    const auto begin=Clock::now();
    // A 3D Layer body's shadow pass, as skia_layer_3d_body.cpp runs it before its draws.
    const std::array<std::shared_ptr<const Particle3DFrame>,1> layer{frame};
    const auto pass=shadows==ShadowCase::cast || shadows==ShadowCase::shadowed?prepare_particle_shadows(layer,metrics,false,false):nullptr;
    const bool ok=draw_particles_3d(*surface->getCanvas(),frame,metrics,false,nullptr,pass.get());
    const double draw_ms=elapsed(begin);const auto wait_begin=Clock::now();
    // Harness-only synchronization, no pixel/counter readback in the timed region.
    context->flushAndSubmit(GrSyncCpu::kYes);
    const double output_wait=elapsed(wait_begin),frame_ms=elapsed(begin);
    if(!ok) {
      EvaluatedScene scene;auto layers=std::make_shared<Layer3DScene>();Layer3DPaintCommand command;command.particles=frame;
      layers->outer_program.push_back(command);scene.layers_3d=layers;PresenterMetrics status;poll_particle_counts(scene,status);
      result["status"]="allocation_or_render_failure";result["failed_frame"]=int(i);
      result["diagnostic"]=QString::fromStdString(status.particle_render_diagnostic.empty()?"Simulation/resource admission failed before image rendering":status.particle_render_diagnostic);
      result["available_body_budget_bytes"]=double(cache.available_image_bytes());break;
    }
    const auto timing=cache.completed_timing();
    if(!timing || timing->simulated_ticks!=1)throw std::runtime_error("Qualification requires completed GPU timestamps and exactly one simulated tick");
    max_checkpoints=std::max(max_checkpoints,unsigned(cache.checkpoint_count()));
    if(i==warmups-1) {
      cache.poll_counters();const auto count=cache.completed_counter();
      if(count.failed || !count.count || *count.count!=work.count || count.capacity_exhausted)
        throw std::runtime_error("GPU live residency does not match requested workload");
      result["verified_live_particles"]=int(*count.count);result["capacity_exhausted"]=false;
    }
    if(i<warmups)continue;
    frames.push_back(frame_ms);draws.push_back(draw_ms);sim.push_back(timing->simulation_ms);render.push_back(timing->render_ms);
    waits.push_back(timing->blocking_wait_ms);output_waits.push_back(output_wait);fence_waits+=timing->blocking_waits;
  }
  result["completed_samples"]=int(frames.size());result["peak_shared_render_reserved_bytes"]=double(cache.peak_bytes());
  result["maximum_retained_history_checkpoints"]=int(max_checkpoints);result["output_status_fence_waits"]=int(fence_waits);
  result["harness_final_sync_calls"]=int(frames.size());
  if(!frames.empty()) {
    result["frame_completed_wall_ms"]=array(frames);result["draw_call_wall_ms"]=array(draws);
    result["simulation_gpu_ms"]=array(sim);result["body_render_gpu_ms"]=array(render);
    result["output_status_wait_ms"]=array(waits);result["final_flush_sync_wall_ms"]=array(output_waits);
    result["frame_completed_wall_p95_ms"]=p95(frames);result["simulation_gpu_p95_ms"]=p95(sim);
    result["body_render_gpu_p95_ms"]=p95(render);result["output_status_wait_p95_ms"]=p95(waits);
    result["final_flush_sync_wall_p95_ms"]=p95(output_waits);
    if(work.count==1000000 && work.curl) {
      result["simulation_1ms_target_met"]=p95(sim)<=1;
      result["body_render_alone_exceeds_4ms"]=p95(render)>4;
      result["completed_output_exceeds_60hz"]=p95(frames)>1000./60;
    }
  }
  if(frames.size()==samples) {
    result["status"]="measured";pixels.resize(1920*1080);
    const auto info=SkImageInfo::Make(1920,1080,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
    if(!surface->readPixels(SkPixmap(info,pixels.data(),1920*sizeof(pixels.front())),0,0))
      throw std::runtime_error("Untimed image comparison readback failed");
  }
  return result;
}
// A white 100 px Vecto circle as one Sprite frame: its square is the circle's bounds, so a
// Sprite particle covers the same footprint as a Disc of equal Size.
std::shared_ptr<const Particle3DSprite> circle_sprite() {
  Document doc;const auto group=doc.create_group({doc.artboard().id});
  const auto circle=doc.create_primitive(PrimitiveKind::circle,{doc.artboard().id,group,0});
  auto value=*doc.find_primitive(circle);value.radius=50;
  if(!doc.replace_primitive(circle,value) || !set_base_fill(doc,circle,{.color=Color{255,255,255,255}}))
    throw std::runtime_error("Cannot author the benchmark circle");
  auto sprite=particle_3d_sprite_source(doc,group,{});
  if(!sprite || sprite->frames.size()!=1)throw std::runtime_error("Benchmark circle produced no Sprite frame");
  return sprite;
}
// Built-in Types against a Vecto circle Sprite at equal Size and count, both render paths.
QJsonArray measure_shapes(OutputRenderer& renderer) {
  const Workload workloads[]{
    {"spread_1m_1px",1000000,1,.05,false,false,false},
    {"spread_1m_4px",1000000,4,.05,false,false,false},
    {"spread_1m_16px",1000000,16,.05,false,false,false},
    {"spread_65536_128px",65536,128,.05,false,false,false},
    {"spread_1m_16px_half",1000000,16,.5,false,false,false},
    {"spread_65536_128px_half",65536,128,.5,false,false,false}};
  const LookShape shapes[]{{Particle3DShape::point},{Particle3DShape::disc},{Particle3DShape::glow},
    {Particle3DShape::sprite,circle_sprite()}};
  // VECTO_PARTICLE3D_SHAPE_FILTER keeps cases whose "workload/shape/path" contains it.
  const char* filter=std::getenv("VECTO_PARTICLE3D_SHAPE_FILTER");
  QJsonArray results;Pixels ignored;
  for(const auto& work:workloads)for(const auto& shape:shapes)
    for(const auto path:{particles3d::RenderPath::tiled,particles3d::RenderPath::sorted_quads}) {
      const auto key=std::string(work.name)+"/"+std::string(kParticle3DShapes[std::size_t(shape.shape)])+"/"+
          (path==particles3d::RenderPath::tiled?"tiled":"sorted_quads");
      if(filter && key.find(filter)==std::string::npos)continue;
      ignored.clear();auto result=measure(renderer,work,path,ignored,shape);
      // FNV-1a over the untimed final image: equal hashes prove a bit-identical result.
      std::uint64_t hash=1469598103934665603ULL;
      for(const auto& pixel:ignored)for(const float channel:pixel)
        for(const auto byte:std::bit_cast<std::array<unsigned char,4>>(channel)){hash^=byte;hash*=1099511628211ULL;}
      result["image_hash"]=QString::number(hash,16);results.append(result);
      // VECTO_PARTICLE3D_SHAPE_DUMP=<directory> also writes each image as raw RGBA float32.
      if(const char* dump=std::getenv("VECTO_PARTICLE3D_SHAPE_DUMP");dump && !ignored.empty()) {
        auto name=key;std::ranges::replace(name,'/','_');
        QFile image(QDir(dump).filePath(QString::fromStdString(name+".f32")));
        if(!image.open(QIODevice::WriteOnly) ||
            image.write(reinterpret_cast<const char*>(ignored.data()),qint64(ignored.size()*sizeof(ignored.front())))<0)
          throw std::runtime_error("Cannot write the benchmark image dump");
      }
    }
  return results;
}
#endif
}
void run_particle3d_stress(const QString& output) {
  int exit_code=1;std::string failure;
  std::thread worker([&] {
    try {
      QDir directory(output);if(!directory.mkpath("."))throw std::runtime_error("Cannot create particle qualification directory");
      QJsonObject report{{"p95_definition","nearest rank: sorted sample ceil(0.95*N), one based"},
        {"scope","Isolated exact output, completed frame wall includes final Ganesh insertion and synchronization; not UI/vsync throughput."},
        {"gpu_render_scope","Compaction, global depth sort, tile pair sort/chunks/merge or quads, output transfer. Final Ganesh body insertion excluded from GPU query; included in completed-frame wall."},
        {"allocation_scope","Shared device RenderBudget high-water including solid reservations and particle buffers, pinned checkpoints and paired images; excludes Ganesh shared cache and harness target. Shared high-water persists across workloads."},
        {"wait_scope","Explicit exact-output status fence waits and harness final flush/sync; production interactive path never changed to wait."},
        {"routing_decision","Keep tiled. No correctness-qualified faster workload class established; F16 quad accumulation is not float32-equivalent."},
        {"all_performance_gates_passed",false}};
      QJsonArray results;
#ifdef __linux__
      OutputRenderer renderer;
      if(vecto::platform::environment_set("VECTO_PARTICLE3D_SHADOW_BENCH")) {
        // Lit and shadowed Normal Glows in a volume sphere, three Area Lights, High quality.
        const Workload shadowed[]{{"spread_1m_normal",1000000,16,.3,false,false,false},
            {"spread_10m_normal",10000000,4,.3,false,false,false}};
        QJsonArray cases;Pixels ignored;
        for(const auto& work:shadowed)for(const auto shadow:{ShadowCase::lit,ShadowCase::cast,ShadowCase::shadowed}) {
          ignored.clear();auto result=measure(renderer,work,particles3d::RenderPath::tiled,ignored,{},shadow);
          result["shadow_case"]=shadow==ShadowCase::lit?"lit, no shadows":shadow==ShadowCase::cast?"lit, cast only (grid built, not read)":
              "lit, cast and receive shadows";
          cases.append(result);
        }
        report["workloads"]=cases;
        QFile file(directory.filePath("particle3d-shadows.json"));
        if(!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson())<0)throw std::runtime_error("Cannot write shadow report");
        failure="Particle shadow benchmark recorded. See particle3d-shadows.json.";exit_code=0;return;
      }
      if(vecto::platform::environment_set("VECTO_PARTICLE3D_SHAPE_BENCH")) {
        report["workloads"]=measure_shapes(renderer);
        QFile file(directory.filePath("particle3d-shapes.json"));
        if(!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson())<0)throw std::runtime_error("Cannot write shape report");
        failure="Particle shape benchmark recorded. See particle3d-shapes.json.";exit_code=0;return;
      }
      const Workload workloads[]{
        {"base_1m_curl_drag",1000000,16,.05,false,true,false},
        {"dust_10m",10000000,1,.001,false,false,true},
        {"spread_1m",1000000,16,.05,false,false,false},
        {"dense_tile_1m",1000000,16,.05,true,false,false},
        {"spread_65536",65536,16,.05,false,false,false},
        {"dense_tile_65536",65536,16,.05,true,false,false},
        {"large_soft_65536",65536,128,.05,false,false,false}};
      for(const auto& work:workloads) {
        Pixels tiled,quads;
        results.append(measure(renderer,work,particles3d::RenderPath::tiled,tiled));
        auto quad=measure(renderer,work,particles3d::RenderPath::sorted_quads,quads);
        if(!tiled.empty() && tiled.size()==quads.size()) {
          double maximum=0,squared=0,peak=0;
          for(std::size_t i=0;i<tiled.size();++i)for(unsigned c=0;c<4;++c) {
            const double delta=std::abs(double(tiled[i][c])-quads[i][c]);
            maximum=std::max(maximum,delta);squared+=delta*delta;peak=std::max(peak,std::abs(double(tiled[i][c])));
          }
          quad["untimed_rgba_max_absolute_error_vs_tiled"]=maximum;
          quad["untimed_rgba_rms_error_vs_tiled"]=std::sqrt(squared/double(tiled.size()*4));
          quad["reference_peak_channel"]=peak;
          quad["image_acceptance"]="No new tolerance adopted; reference uses per-fragment F16 versus tiled float32 accumulation.";
        }
        results.append(quad);report["workloads"]=results;
        QFile file(directory.filePath("particle3d-stress.json"));
        if(!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson())<0)throw std::runtime_error("Cannot write qualification report");
      }
      // A completed report is not a passed performance gate. Nonzero is deliberate.
      failure="Particle qualification recorded; production performance gates remain unmet. See particle3d-stress.json.";
#else
      report["status"]="unsupported_platform";report["workloads"]=results;
      QFile file(directory.filePath("particle3d-stress.json"));
      if(file.open(QIODevice::WriteOnly))file.write(QJsonDocument(report).toJson());
      failure="Native particle3d stress backend is currently implemented only for Linux Vulkan.";
#endif
    } catch(const std::exception& error) {failure=error.what();}
  });worker.join();
  std::fprintf(stderr,"%s\n",failure.c_str());QCoreApplication::exit(exit_code);
}
}
