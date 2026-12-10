#include "vecto/core/layer_3d_scene.hpp"
#include "output_path_tracer.hpp"
#include "include/core/SkSurface.h"

#ifdef VECTO_HAS_SOLID_RENDER
#include "skia_layer_3d_sources.hpp"
#include "skia_layer_3d_body.hpp"
#include "skia_render_caches.hpp"
#include "particles_3d_objects.hpp"
#include "solid/render/artwork_raster.hpp"
#include "solid/render/host_artwork.hpp"
#include "solid/render/instance_batch_scene.hpp"
#include "solid/render/primary_replay.hpp"
#include "solid/render/offline_render.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/application/output_limits.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spatial_scene.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#endif

namespace vecto::renderer {
#ifdef VECTO_HAS_SOLID_RENDER
namespace {
// Output texels per workspace unit a card needs: the largest magnification of the
// camera's projection over the card's corners in front of the camera, in output
// pixels (perspective magnification peaks at the nearest corner of a planar quad).
double card_scale(const core::CameraView& camera, const solid::GatheredCard& card, double scale) noexcept {
  const auto plane_to_view=core::compose(camera.world_to_view,card.placement);
  const auto projection=camera.project(plane_to_view);
  const auto k=core::camera_intrinsics(camera);
  double best=0;
  for (unsigned corner=0;corner<4;++corner) {
    const core::Point p{corner&1 ? card.bounds.width : 0,corner&2 ? card.bounds.height : 0};
    if (!k.orthographic && !(plane_to_view.map({p.x,p.y,0}).z>std::max(camera.near_depth(),1e-6))) continue;
    for (const auto axis:{core::Point{1,0},core::Point{0,1}})
      if (const auto d=projection.differential(p,axis)) best=std::max(best,std::hypot(d->x,d->y));
  }
  return best*scale;
}
struct Planes final {
  std::vector<solid::SolidArtworkPlane> planes;
  double factor{1}; // Below 1: the offline texel budget lowered every plane's resolution.
};
// The artwork planes of `gather` with host textures, rasterized synchronously on this
// output worker at their projected output footprint (never the canvas preview bound):
// the board plane at exactly the output's pixels over the whole output rectangle
// (bleed included), each card at the densest texel rate its projection needs, neither
// below the canvas rule. Unique source textures share solid::kOutputTexelBudget.
Planes artwork_planes(OutputRenderer& output, const core::EvaluatedScene& scene, const solid::SolidGather& gather,
    const core::CameraView& camera, const core::ArtboardIntent& artboard, core::Rect region, double scale,
    std::stop_token stop, const Layer3DSourceSet& layer_sources) {

  struct Plane final {
    core::Uuid id;
    const std::vector<std::size_t>* items;
    core::Rect world;
    bool card{};
    core::SpatialMatrix placement; // Artboard spatial from the plane's local (world-rect-relative) coordinates.
    std::uint32_t participant{~0u};
  };
  std::vector<Plane> planes;
  std::vector<double> scales;
  const auto board=std::ranges::find(scene.artboards,gather.artboard,&core::EvaluatedArtboard::id);
  // One source covers the complete output rectangle, with its negative bleed origin.
  // It supplies both physical z=0 artwork and the optional camera receiver proxy.
  const auto proxy_placement=solid::camera_receiver_plane_placement(camera,artboard.width,artboard.height,gather);
  if (board!=scene.artboards.end() && (!gather.artwork_items.empty() || (!gather.layer && board->color.alpha>0))) {
    const core::SpatialMatrix origin{{1,0,0,region.x, 0,1,0,region.y, 0,0,1,0, 0,0,0,1}};
    planes.push_back({board->id,&gather.artwork_items,region,false,origin});
    scales.push_back(scale);
  }
  for (std::size_t n=0;n<gather.cards.size();++n) {
    const auto& card=gather.cards[n];
    planes.push_back({card.owner,&card.items,card.bounds,true,card.placement,std::uint32_t(gather.card_participants[n])});
    scales.push_back(std::max(card_scale(camera,card,scale),solid::canvas_artwork_scale(card.bounds)));
  }
  std::vector<core::Rect> worlds;
  for (const auto& plane:planes) worlds.push_back(plane.world);
  std::vector<solid::ArtworkRaster> rasters;
  Planes result;
  result.factor=solid::fit_artwork_rasters(worlds,scales,solid::kArtworkMaxSide,application::maximum_output_pixels,
                                           solid::kOutputTexelBudget,rasters);
  for (std::size_t index=0;index<planes.size();++index) {
    const auto& plane=planes[index];
    const auto& raster=rasters[index];
    if (!raster.width || !raster.height) continue;
    auto reduced=layer_3d_source_scene(layer_sources,*plane.items,plane.card);
    // Cards are traced from their flat source artwork; their own placement is the plane's.
    if (plane.card) {core::restore_spatial_sources(reduced);core::expose_spatial_sources(reduced,plane.world);}
    else std::erase_if(reduced.artboards,[&](const core::EvaluatedArtboard& b) { return b.id!=plane.id; });
    auto reservation=layer_sources.index->budget->reserve(solid::RenderAllocation::textures,
        solid::artwork_chain_texels(raster.width,raster.height)*sizeof(solid::Pixel));
    solid::HostArtworkLevels levels(raster.width,raster.height,gather.rendering_space);
    (void)output.render_artwork(reduced,raster.width,raster.height,{plane.world.x,plane.world.y},raster.scale,plane.card || gather.layer.has_value(),
        [&](std::uint32_t y,std::span<const std::array<float,4>> rows) { levels.rows(y,rows); },stop);
    auto texture=std::make_shared<solid::CanvasTexture>();
    texture->rendering_space=gather.rendering_space;
    texture->width=raster.width; texture->height=raster.height;
    texture->pixels=std::move(levels).finish();texture->reservation=std::move(reservation);
    result.planes.push_back({plane.id,plane.placement,raster.plane_width,raster.plane_height,texture,
        plane.card ? solid::ArtworkRepresentation::spatial_card : solid::ArtworkRepresentation::physical_artwork,plane.participant});
    if (!plane.card && proxy_placement)
      result.planes.push_back(solid::camera_proxy_plane(result.planes.back(),*proxy_placement));
  }
  return result;
}
}
struct OutputPathTracer::Impl {
  solid::OfflineRenderer renderer;
  std::uint64_t generation{};
  // Render caches every 3D Layer body this tracer builds draws with, as the canvas keeps them per
  // layer: its 3D Particle Systems keep their GPU pipelines and simulation from frame to frame. A
  // fresh cache per body prepared the particle pipelines again for every frame (the canvas showed
  // "Preparing 3D particles" while Full Frames rendered a 3D Layer in the background).
  std::shared_ptr<RenderCaches> layer_caches=std::make_shared<RenderCaches>();
  // Each layer's Object particle exports (particles-3d.md 8.7), kept like the caches they read:
  // a system unchanged between frames keeps its instances. Declared after `layer_caches`.
  std::unordered_map<core::Layer3DKey,std::unique_ptr<ParticleObjectExports>,core::Layer3DKeyHash> object_exports;
};
OutputPathTracer::OutputPathTracer() : impl_(std::make_unique<Impl>()) {}
OutputPathTracer::~OutputPathTracer() = default;
bool OutputPathTracer::available() noexcept { return true; }
bool OutputPathTracer::traces(const core::Document& document) noexcept { return solid::document_traces(document); }
std::optional<TracedOutput> OutputPathTracer::trace(OutputRenderer& output, const core::EvaluatedScene& scene,
    const core::Document& sampled, const core::Uuid& artboard, std::uint32_t width, std::uint32_t height,
    double scale, core::Point origin, const OutputTraceOptions& options, std::stop_token stop) {
  if (!core::inspect_layer_3d_support(sampled).supported() ||
      (scene.layers_3d && !scene.layers_3d->support.supported()))
    throw std::runtime_error(std::string(core::kLayer3DCheckpointDiagnostic));
  if (!scene.layers_3d) return std::nullopt;
  std::vector<core::Layer3DKey> keys;
  for (const auto& layer:scene.layers_3d->layers) if (layer.key.artboard==artboard) keys.push_back(layer.key);
  if (keys.empty()) return std::nullopt;
  const auto gathers=solid::gather_layers_3d(scene,sampled,keys);
  if (!width || !height || !std::isfinite(scale) || !(scale>0)) throw std::runtime_error("Invalid 3D output film");
  const auto* board=sampled.find_artboard(artboard);
  if (!board) throw std::runtime_error("3D output artboard is missing");
  std::string camera_error;
  // The output camera as the frame evaluated it (a Solved Camera's graph writes included), as the cards see it;
  // the sampled document has the graph's inputs restored.
  const auto* first=core::find_layer_3d(*scene.layers_3d,keys.front());
  const auto camera=first && first->camera ? first->camera : core::output_camera_view(sampled,*board,&camera_error);
  if (!camera) throw std::runtime_error("3D output camera unavailable: "+camera_error);
  TracedOutput traced;traced.scene=scene;
  const auto generation=++impl_->generation;
  if (std::uint64_t(width)*height>(512ULL<<20)/8/keys.size())
    throw std::runtime_error("3D output bodies exceed the shared retained-body budget");
  const core::Rect world{origin.x,origin.y,width/scale,height/scale};
  const auto source_index=index_layer_3d_sources(scene,impl_->renderer.budget());
  // Publication order is parent before child. Prepare complete child bodies first.
  for (auto key=keys.rbegin();key!=keys.rend();++key) {
  const auto* scope=core::find_layer_3d(*scene.layers_3d,*key);
  const auto& gather=gathers.at(*key);
  auto sources=std::make_shared<const Layer3DSourceSet>(prepare_layer_3d_sources(source_index,*scope));
  auto program=std::make_shared<const solid::PrimaryCompositionProgram>(solid::compile_primary_composition(*scope,gather));
  auto body_surface=output.layer_surface(width,height);
  auto* body_context=body_surface ? body_surface->recordingContext() : nullptr;
  Layer3DBodyBuilder builder(sources,*scope,program,std::move(body_surface),world,generation,0,0,{}, {},traced.bodies,0,impl_->renderer.budget(),
      Layer3DRegionMode::traced_replacement,*camera,false,impl_->layer_caches);
  builder.particle_solids(gather.objects);
  auto input=solid::gathered_input(gather);
  // Object particles (particles-3d.md 8.7): each system's instances, exported from the
  // simulation the body draws and waited for.
  std::string object_note;
  if (!gather.particle_systems.empty()) {
    std::vector<ParticleObjectRequest> requests;
    for (const auto& [owner,participant]:gather.particle_systems)
      for (const auto& command:scope->body_program)
        if (command.operation==core::Layer3DPaintOperation::draw_particles && command.particles &&
            command.particles->owner==owner) {
          // The frame the layer's body draws: the body then finds its simulation done.
          requests.push_back({body_particle_frame(*impl_->layer_caches,command.particles,*camera,true),participant});
          break;
        }
    auto& exports=impl_->object_exports[*key];
    if (!exports) exports=std::make_unique<ParticleObjectExports>();
    auto exported=exports->batches(*impl_->layer_caches,body_context,requests,input.rendering_space,
        scene.quality==core::EvaluationQuality::final,true);
    input.instance_batches=std::move(exported.batches);
    object_note=std::move(exported.diagnostic);
  }
  input.primary_program=program;input.camera=*camera;input.width=width;input.height=height;
  input.film=solid::film_for_region(world);
  input.artboard_width=board->width;input.artboard_height=board->height;input.artboard_color={0,0,0,0};
  auto planes=artwork_planes(output,scene,gather,*camera,*board,world,scale,stop,*sources);
  input.artwork=std::move(planes.planes);input.artwork_texel_budget=solid::kOutputTexelBudget;
  const auto target=std::max(1u,options.sample_limit ? std::min(*options.sample_limit,input.settings.sample_ceiling) : input.settings.sample_ceiling);
  // Nothing to trace at this frame, as Object particles without live copies (a frame before the
  // first birth): the tracer refuses an empty scene, so each region keeps its untraced content.
  const bool untraced=input.objects.empty() && input.catchers.empty() && input.lights.empty() &&
      input.artwork.empty() && !solid::has_batch_instances(input);
  while (auto region=builder.advance()) {
    if (stop.stop_requested()) throw std::runtime_error("Render cancelled");
    if (untraced) {
      solid::PrimaryRegionResult result;result.input=*region;result.complete=true;
      const unsigned count=region->width*region->height;
      result.pixels.resize(count);
      for (unsigned n=0;n<count;++n)
        result.pixels[n]=solid::replay_primary_pixel(*region,n,region->width,region->height,{},{}).color;
      builder.accept_region(std::move(result));
      continue;
    }
    input.primary_region=std::make_shared<const solid::PrimaryRegionInput>(*region);
    // Samples describe this region's film and its owning layer's budget. Adding
    // independent films would report a different quality than the layer requests.
    // Keep progress monotonic within a region when a failed GPU restarts on CPU.
    unsigned reported{};
    const auto progress=[&](unsigned samples,unsigned ceiling) {
      if (samples>reported) {
        reported=samples;
        if (options.progress) options.progress(samples,ceiling);
      }
    };
    const auto frame=impl_->renderer.render(input,{solid::PreviewDevice::automatic,options.sample_limit,progress},stop);
    progress(target,target);
    auto result_reservation=impl_->renderer.budget()->reserve(solid::RenderAllocation::staging,frame.pixels.size()*sizeof(solid::Pixel));
    solid::PrimaryRegionResult result;result.input=*region;result.complete=true;result.pixels.resize(frame.pixels.size());
    for (std::size_t n=0;n<frame.pixels.size();++n) {
      const auto pixel=frame.pixels[n];
      result.pixels[n]={solid::half_float(pixel.r),solid::half_float(pixel.g),solid::half_float(pixel.b),solid::half_float(pixel.a)};
    }
    builder.accept_region(std::move(result));
    traced.summary=frame.backend+", "+std::to_string(frame.samples)+" spp"+(frame.denoised ? ", denoised" : "")+
        (frame.fallback.empty() ? std::string{} : ", fallback: "+frame.fallback)+
        (frame.environment_error.empty() ? std::string{} : ", "+frame.environment_error);
  }
  traced.bodies.push_back(builder.finish());
  if (traced.summary.empty()) traced.summary="3D Layer artwork";
  if (!object_note.empty()) traced.summary+=", "+object_note;
  const auto stats=builder.stats();
  if (stats.readbacks) traced.summary+=", CPU prefix readback: "+std::to_string(stats.readback_bytes)+" bytes, "+
      std::to_string(stats.readback_ms)+" ms";
  if (planes.factor<1) traced.summary+=", artwork planes at "+std::to_string(int(std::floor(planes.factor*100)))+
      "% of output resolution (texture memory budget)";
  }
  return traced;
}

#else
struct OutputPathTracer::Impl {};
OutputPathTracer::OutputPathTracer() = default;
OutputPathTracer::~OutputPathTracer() = default;
bool OutputPathTracer::available() noexcept { return false; }
bool OutputPathTracer::traces(const core::Document&) noexcept { return false; }
std::optional<TracedOutput> OutputPathTracer::trace(OutputRenderer&, const core::EvaluatedScene&, const core::Document&,
    const core::Uuid&, std::uint32_t, std::uint32_t, double, core::Point, const OutputTraceOptions&, std::stop_token) {
  return std::nullopt;
}
#endif
} // namespace vecto::renderer
