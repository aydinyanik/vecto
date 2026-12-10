#include "vecto/platform/environment.hpp"
#include "vecto/core/material_field_map.hpp"
#include "path_tracer_artwork.hpp"
#include "solid/render/artwork_raster.hpp"
#include "solid/render/external_artwork.hpp"
#include "solid/render/host_artwork.hpp"
#include "../../renderer/skia_output.hpp"
#include "../../renderer/skia_solid_artwork.hpp"
#include "../../renderer/skia_layer_3d_sources.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/spatial_scene.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>

namespace vecto::ui::windows {
// Every Material Output Size fits an exported artwork image (MAT-013).
static_assert(renderer::kSolidArtworkMaxSide>=core::kMaterialOutputSizes.back());
// Host copies for renderers without the GPU interop: one thread with its own
// non-interactive Ganesh output context (renderer::OutputRenderer) renders and reads
// each changed plane back there; the UI thread only queues jobs and adopts results.
// The thread lives as long as the PathTracerArtwork: turning the tracer off cancels
// its work (cancel()) without waiting for it, and only teardown joins it.
struct PathTracerArtwork::Host final {
  struct Job final {
    std::string id;
    std::uint64_t serial{}, epoch{};
    std::shared_ptr<const core::EvaluatedScene> scene;
    solid::ArtworkRaster raster;
    core::Point origin;
    bool transparent{};
    core::RenderingSpace space{core::RenderingSpace::acescg};
    core::AffineTransform artwork_from_world;
    std::shared_ptr<solid::RenderBudget> budget;
  };
  struct Result final {
    std::uint64_t serial{};
    std::vector<solid::Pixel> levels;
    std::string error;
    std::shared_ptr<solid::RenderBudget::Reservation> reservation;
  };
  std::mutex mutex;
  std::condition_variable_any condition;
  std::deque<Job> jobs; // At most one per plane: a newer job replaces it.
  std::unordered_map<std::string, Result> results;
  std::uint64_t epoch{};   // cancel() discards results of jobs queued before it.
  std::stop_source running; // Cancels the job in flight.
  std::function<void()> ready;
  std::jthread thread;

  explicit Host(std::function<void()> notify) : ready(std::move(notify)) {
    thread=std::jthread([this](std::stop_token stop) { run(stop); });
  }
  ~Host() {
    thread.request_stop();
    cancel();
    condition.notify_all();
  }
  // Drops queued jobs and results and stops the job in flight; never waits for it.
  void cancel() noexcept {
    std::lock_guard lock(mutex);
    ++epoch; jobs.clear(); results.clear(); running.request_stop();
  }
  void queue(Job job) {
    {
      std::lock_guard lock(mutex);
      std::erase_if(jobs,[&](const Job& queued) { return queued.id==job.id; });
      results.erase(job.id);
      job.epoch=epoch;
      jobs.push_back(std::move(job));
    }
    condition.notify_one();
  }
  void run(std::stop_token stop) {
    std::optional<renderer::OutputRenderer> output; // Created, used and destroyed on this thread.
    for (;;) {
      Job job;
      std::stop_token cancelled;
      {
        std::unique_lock lock(mutex);
        condition.wait(lock,stop,[&] { return !jobs.empty(); });
        if (stop.stop_requested()) return;
        job=std::move(jobs.front()); jobs.pop_front();
        running=std::stop_source{}; cancelled=running.get_token();
      }
      Result result{job.serial,{},{},{}};
      try {
        if (!output) output.emplace();
        if (job.budget) result.reservation=job.budget->reserve(solid::RenderAllocation::textures,
            solid::artwork_chain_texels(job.raster.width,job.raster.height)*sizeof(solid::Pixel));
        solid::HostArtworkLevels levels(job.raster.width,job.raster.height,job.space);
        (void)output->render_artwork(*job.scene,job.raster.width,job.raster.height,job.origin,job.raster.scale,
            job.transparent,[&](std::uint32_t y,std::span<const std::array<float,4>> rows) { levels.rows(y,rows); },
            cancelled,job.artwork_from_world);
        result.levels=std::move(levels).finish();
      } catch (const std::exception& e) {
        if (stop.stop_requested()) return;
        if (cancelled.stop_requested()) continue;
        result.error=e.what();
      }
      {
        std::lock_guard lock(mutex);
        // Cancelled meanwhile, or a newer job for the plane supersedes this result.
        if (job.epoch!=epoch || std::ranges::any_of(jobs,[&](const Job& queued) { return queued.id==job.id; })) continue;
        results[job.id]=std::move(result);
      }
      if (ready) ready();
    }
  }
};

namespace {
// Paint equality of one plane item. Spatial cards are traced from their flat source,
// so their projected bounds (which follow the camera) do not change the texture.
bool same_plane_item(const core::DrawItem& a, const core::DrawItem& b) {
  if (bool(a.spatial_card)!=bool(b.spatial_card) || a.paint_visible!=b.paint_visible ||
      a.filter_input!=b.filter_input || a.image_pending!=b.image_pending) return false;
  if (!a.spatial_card) return core::same_draw_item(a,b);
  const auto& ca=*a.spatial_card;
  const auto& cb=*b.spatial_card;
  if (!(ca.source_bounds==cb.source_bounds) || !(ca.source_visual_bounds==cb.source_visual_bounds) ||
      ca.source_visible!=cb.source_visible) return false;
  auto flat=b;
  flat.transformed_bounds=a.transformed_bounds; flat.visual_bounds=a.visual_bounds;
  return core::same_draw_item(a,flat);
}
}

PathTracerArtwork::PathTracerArtwork(std::function<void()> host_ready) : host_ready_(std::move(host_ready)) {}
PathTracerArtwork::~PathTracerArtwork() = default;
void PathTracerArtwork::clear() noexcept {
  field_maps_.clear();
  cache_.clear();
  if (host_) host_->cancel(); // The thread stays for the next session; nothing waits here.
}
bool PathTracerArtwork::same(const Key& cached, const Key& next) {
  if (cached.width!=next.width || cached.height!=next.height || cached.scale!=next.scale ||
      cached.quality!=next.quality || cached.space!=next.space ||
      cached.values!=next.values || cached.items.size()!=next.items.size() || !(cached.scopes==next.scopes))
    return false;
  const auto& before=cached.retained.view();
  const auto& after=next.retained.view();
  for (std::size_t n=0;n<next.items.size();++n) {
    const auto a=cached.items[n],b=next.items[n];
    if (a>=before.size() || b>=after.size() || !same_plane_item(before[a],after[b])) return false;
  }
  return true;
}
std::vector<solid::SolidMaterialArtwork> PathTracerArtwork::material_textures(const core::EvaluatedScene& scene,
    const solid::SolidGather& gather,const core::CameraView& camera,
    const std::optional<std::array<unsigned char,16>>& device,bool host,
    std::shared_ptr<const renderer::Layer3DSourceIndex> source_index,std::shared_ptr<solid::RenderBudget> budget,const char* renderer_name) {
  std::vector<solid::SolidMaterialArtwork> result;
  if(device && !host)for(const auto& object:gather.objects) {
    const auto* surface=solid::solid_frame_surface(object);
    if(!surface)continue;
    const auto& resolved=*surface;
    for(const auto& map:{resolved.field_map,resolved.field_map?resolved.field_map->scale:nullptr})
      if(map && std::ranges::none_of(result,[&](const auto& item){return item.owner==resolved.tag && item.texture->field_source==map;}))
        if(auto texture=field_maps_.get(map,renderer_name))result.push_back({resolved.tag,std::move(texture)});
  }
  std::unordered_map<std::string,const core::GltfTextureBinding*> requested;
  for(const auto& object:gather.objects) {
    const auto* surface=solid::solid_frame_surface(object);
    if(!surface)continue;
    // A Material graph's Canvas Texture slots (shader-graph.md 8.3).
    for(const auto& texture:surface->program_textures)
      if(!texture.binding.artboard.empty())requested.emplace(texture.binding.artboard,&texture.binding);
  }
  if(!requested.empty() && !source_index)source_index=renderer::index_layer_3d_sources(scene,std::move(budget));
  bool complete=true;std::string failure;
  for(const auto& [id,map]:requested) {
    solid::SolidGather source;source.artboard=core::Uuid{id};source.rendering_space=gather.rendering_space;
    // A Material channel is drawn from its evaluated capture (procedural-materials.md 9);
    // until the evaluator published it the slot keeps its neutral value.
    const core::EvaluatedScene* channel=nullptr;
    if(!map->material_object.empty()) {
      const auto found=std::ranges::find_if(scene.material_channels,[&](const auto& entry){return entry.first==id;});
      if(found==scene.material_channels.end() || !found->second)continue;
      channel=found->second.get();
      for(std::size_t i=0;i<channel->items.size();++i)source.artwork_items.push_back(i);
    } else for(std::size_t i=0;i<scene.items.size();++i)
      if(map->artwork_group.empty() ? scene.items[i].artboard_owner==source.artboard :
          std::ranges::find(map->artwork_members,scene.items[i].owner)!=map->artwork_members.end())source.artwork_items.push_back(i);
    const auto captured=planes(scene,source,camera,device,host,source_index,map,channel);
    complete=complete && ready_;if(!error_.empty())failure=error_;
    if(!captured.empty())result.push_back({source.artboard,captured.front().texture});
  }
  std::ranges::sort(result,{},[](const auto& item){return item.owner.text();});
  ready_=complete;error_=std::move(failure);return result;
}
std::vector<solid::SolidArtworkPlane> PathTracerArtwork::planes(const core::EvaluatedScene& scene,
    const solid::SolidGather& gather, const core::CameraView& camera,
    const std::optional<std::array<unsigned char,16>>& device, bool host,
    std::shared_ptr<const renderer::Layer3DSourceIndex> source_index,const core::GltfTextureBinding* material_source,
    const core::EvaluatedScene* material_scene) {
  error_.clear();
  if (scene_identity_!=scene.paint_identity) {
    std::unordered_set<std::string> live;
    if (scene.layers_3d) for (const auto& layer:scene.layers_3d->layers)
      live.insert(std::to_string(core::Layer3DKeyHash{}(layer.key)));
    for (const auto& board:scene.artboards) live.insert(board.id.text());
    // A shared capture store serves every native layer. Keep all live Material
    // sources, including those requested by another layer later in this frame.
    std::unordered_set<const core::GltfFrame*> frames;
    const auto keep=[&](const core::ResolvedSurfaceMaterial& resolved) {
      for(const auto& texture:resolved.program_textures)
        if(!texture.binding.artboard.empty())live.insert(texture.binding.artboard);
    };
    for(const auto& item:scene.items) {
      if(item.surface_material)keep(*item.surface_material);
      const auto frame=item.image_pixels?std::dynamic_pointer_cast<const core::GltfFrame>(item.image_pixels->external):nullptr;
      if(!frame || !frames.insert(frame.get()).second)continue;
      for(const auto& node:frame->surface_materials)for(const auto& assignment:node)keep(assignment);
    }
    // Every published Material channel capture is live, also one no mesh reads (3D Preview).
    for(const auto& entry:scene.material_channels)live.insert(entry.first);
    std::erase_if(cache_,[&](const auto& entry) {return !live.contains(entry.first.substr(0,entry.first.find(':')));});
    scene_identity_=scene.paint_identity;
  }
  std::optional<renderer::Layer3DSourceSet> layer_sources;
  if (gather.layer && scene.layers_3d)
    if (const auto* layer=core::find_layer_3d(*scene.layers_3d,*gather.layer))
      layer_sources=renderer::prepare_layer_3d_sources(source_index ? source_index : renderer::index_layer_3d_sources(scene),*layer);
  const auto& source_scene=layer_sources ? layer_sources->index->scene : material_scene ? *material_scene : scene;
  struct Plane final {
    core::Uuid id;
    const std::vector<std::size_t>* items;
    core::Rect world;
    bool card{};
    core::SpatialMatrix placement;
    std::vector<double> values;
    std::uint32_t participant{~0u};
  };
  std::vector<Plane> planes;
  core::AffineTransform artwork_from_world;
  const bool group_source=material_source && !material_source->artwork_group.empty();
  if(group_source) {
    const auto proxy=std::ranges::find(scene.manipulation_proxies,material_source->artwork_group,&core::ManipulationProxy::owner);
    if(proxy==scene.manipulation_proxies.end() || gather.artwork_items.empty()) {error_="Group texture is empty; restore its artwork or choose another Source";ready_=true;return {};}
    const auto inv=core::inverse(proxy->world_matrix);
    if(!inv) {error_="Group texture has a singular transform";ready_=true;return {};}
    artwork_from_world=*inv;
    const auto& b=material_source->artwork_bounds;
    const auto& m=*inv;
    planes.push_back({gather.artboard,&gather.artwork_items,b,false,{},
      {b.x,b.y,b.width,b.height,m.a,m.b,m.c,m.d,m.tx,m.ty}});
  }
  // A Material channel covers its Material's artboard: the capture's board plane.
  const auto& boards=material_scene ? material_scene->artboards : scene.artboards;
  const auto board_id=material_scene && !material_scene->items.empty() ?
      material_scene->items.view().front().artboard_owner : gather.artboard;
  const auto board=std::ranges::find(boards,board_id,&core::EvaluatedArtboard::id);
  // One source texture carries the board artwork and background. The physical
  // placement removes workspace layout; only its camera proxy depends on the view.
  const auto proxy_placement=board!=boards.end() ?
      solid::camera_receiver_plane_placement(camera,board->width,board->height,gather) : std::nullopt;
  if (!group_source && board!=boards.end() && (!gather.artwork_items.empty() || (!gather.layer && board->color.alpha>0))) {
    const auto c=gather.layer ? core::Color{0,0,0,0} : board->color;
    const auto from_workspace=core::inverse(core::affine_from(board->transform));
    const core::SpatialMatrix origin{{1,0,0,board->world_bounds.x, 0,1,0,board->world_bounds.y, 0,0,1,0, 0,0,0,1}};
    if (from_workspace) planes.push_back({board->id,&gather.artwork_items,board->world_bounds,false,
        core::compose(core::spatial_matrix(*from_workspace),origin),
        {board->width,board->height,board->world_bounds.x,board->world_bounds.y,board->world_bounds.width,
         board->world_bounds.height,c.red,c.green,c.blue,c.alpha}});
  }
  for (std::size_t n=0;n<gather.cards.size();++n) {
    const auto& card=gather.cards[n];
    planes.push_back({card.owner,&card.items,card.bounds,true,card.placement,
        {card.bounds.x,card.bounds.y,card.bounds.width,card.bounds.height},std::uint32_t(gather.card_participants[n])});
  }
  // Unique source rasters share one budget (solid::artwork_raster keeps the
  // projection, the rounded extent and the plane's UV mapping identical).
  const auto layer_prefix=(gather.layer ? std::to_string(core::Layer3DKeyHash{}(*gather.layer)) : gather.artboard.text())+":";
  // A Material channel capture is drawn at its Material's preview texture size (MAT-013:
  // Output Size limited by Preview Size, up to 8192), outside the canvas artwork limits
  // below; its memory is the render budget's.
  const std::uint32_t material_size=material_scene && board!=boards.end() ? board->material_preview_size : 0;
  std::vector<solid::ArtworkRaster> rasters;
  if (material_size) {
    for (const auto& plane:planes) {
      const auto extent=core::material_texture_extent(plane.world.width,plane.world.height,material_size);
      rasters.push_back(solid::artwork_raster(plane.world,extent.scale,material_size,
          std::size_t(material_size)*material_size));
    }
  } else {
    std::vector<core::Rect> worlds;
    std::vector<double> scales;
    for (const auto& plane:planes) { worlds.push_back(plane.world); scales.push_back(solid::canvas_artwork_scale(plane.world)); }
    std::size_t pinned_texels{};
    for (const auto& [key,entry]:cache_) if (!key.starts_with(layer_prefix) && entry.texture && !entry.material)
      pinned_texels+=solid::artwork_chain_texels(entry.texture->width,entry.texture->height);
    if (pinned_texels>=solid::kCanvasTexelBudget) {
      error_="3D artwork suspended: shared texture budget exhausted";ready_=false;return {};
    }
    (void)solid::fit_artwork_rasters(worlds,scales,solid::kCanvasArtworkMaxSide,
        std::size_t(solid::kCanvasArtworkMaxSide)*solid::kCanvasArtworkMaxSide,solid::kCanvasTexelBudget-pinned_texels,rasters);
  }
  if (host && !host_) host_=std::make_unique<Host>(host_ready_);
  std::vector<solid::SolidArtworkPlane> result;ready_=true;
  std::unordered_set<std::string> used;
  const auto& items=source_scene.items.view();
  for (std::size_t index=0;index<planes.size();++index) {
    const auto& plane=planes[index];
    const auto layer_id=gather.layer ? std::to_string(core::Layer3DKeyHash{}(*gather.layer)) : gather.artboard.text();
    const auto occurrence=plane.participant<gather.participants.size() ?
        core::Layer3DParticipantIdHash{}(gather.participants[plane.participant].id) : std::size_t{};
    const auto cache_id=layer_id+":"+plane.id.text()+":"+std::to_string(occurrence);
    const auto& raster=rasters[index];
    const auto width=raster.width,height=raster.height;
    if (!width || !height) continue;
    Key key;
    key.retained=source_scene.items; key.items=*plane.items; key.values=plane.values;
    key.width=width; key.height=height; key.scale=raster.scale; key.quality=scene.quality; key.space=gather.rendering_space;
    std::ranges::sort(key.items);
    // Opacity, blending, filters and clips of enclosing scopes paint the plane too.
    if (layer_sources) {
      std::vector<std::size_t> relevant;
      for (const auto item:key.items) {
        const auto& scopes=layer_sources->index->item_scopes.at(item);
        relevant.insert(relevant.end(),scopes.begin(),scopes.end());
      }
      std::ranges::sort(relevant);relevant.erase(std::unique(relevant.begin(),relevant.end()),relevant.end());
      for (const auto scope:relevant)
        if (std::ranges::find(layer_sources->enclosing_scopes,scope)==layer_sources->enclosing_scopes.end())
          key.scopes.push_back(source_scene.paint_scopes[scope]);
    } else for (const auto& scope:source_scene.paint_scopes) {
      const auto first=std::ranges::lower_bound(key.items,scope.begin);
      if (first!=key.items.end() && *first<scope.end) key.scopes.push_back(scope);
    }
    used.insert(cache_id);
    auto found=cache_.find(cache_id);
    const bool fresh=found==cache_.end() || !same(found->second.key,key);
    const bool want_host=host && (fresh || (!found->second.host_job && !found->second.host_failed &&
                                            found->second.texture->pixels.empty()));
    std::shared_ptr<const core::EvaluatedScene> reduced;
    if (fresh || want_host) {
      core::EvaluatedScene copy;
      if (layer_sources) copy=renderer::layer_3d_source_scene(*layer_sources,key.items,plane.card);
      else {
        std::vector<bool> keep(items.size());
        for (const auto item:key.items) if (item<keep.size()) keep[item]=true;
        copy=solid::filter_scene_items(material_scene ? *material_scene : scene,keep);
      }
      // Cards are traced from their flat source artwork; their own placement is the plane's.
      if (plane.card) {core::restore_spatial_sources(copy);core::expose_spatial_sources(copy,plane.world);}
      else if(!group_source) std::erase_if(copy.artboards,[&](const core::EvaluatedArtboard& b) { return b.id!=plane.id; });
      reduced=std::make_shared<const core::EvaluatedScene>(std::move(copy));
    }
    if (fresh) {
      const auto capture_start=std::chrono::steady_clock::now();
      auto texture=std::make_shared<solid::CanvasTexture>();
      texture->rendering_space=gather.rendering_space;
      texture->width=width; texture->height=height;
      if (device) {
        if (source_index) texture->reservation=source_index->budget->reserve(solid::RenderAllocation::textures,
            std::size_t(width)*height*8);
        std::string error;
        if (auto exported=renderer::render_solid_artwork(*reduced,{plane.world.x,plane.world.y},raster.scale,width,height,
                                                                 !plane.card && !gather.layer && !group_source,error,artwork_from_world)) {
          auto external=std::make_shared<solid::ExternalArtwork>();
          external->memory_fd=exported->image.memory_fd; external->bytes=exported->image.bytes;
          external->dedicated=exported->image.dedicated; external->ready_fd=exported->ready_fd;
          external->width=exported->image.width; external->height=exported->image.height;
          external->device_uuid=*device;
          if (texture->reservation) texture->reservation->resize(external->bytes);
          texture->external=std::move(external);
        } else error_=error;
      }
      if(vecto::platform::environment_set("VECTO_ARTWORK_CAPTURE_TRACE"))std::fprintf(stderr,
          "Artwork capture source=%s width=%u height=%u gpu_bytes=%llu elapsed_ms=%.3f budget_texels=%llu\n",
          plane.id.text().c_str(),width,height,static_cast<unsigned long long>(texture->external?texture->external->bytes:0),
          std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-capture_start).count(),
          static_cast<unsigned long long>(solid::kCanvasTexelBudget));
      auto& entry=cache_[cache_id];
      entry.key=std::move(key); entry.texture=std::move(texture); entry.host_job=0; entry.host_failed=false;
      entry.material=material_size!=0;
      found=cache_.find(cache_id);
    }
    auto& entry=found->second;
    if (want_host) {
      static std::uint64_t serial=0;
      entry.host_job=++serial;
      host_->queue({cache_id,entry.host_job,0,reduced,raster,{plane.world.x,plane.world.y},plane.card || gather.layer.has_value() || group_source,gather.rendering_space,artwork_from_world,source_index ? source_index->budget : nullptr});
    }
    if (host_ && entry.host_job) {
      // Adopt a finished host copy: a new texture identity, so renderers upload it.
      std::lock_guard lock(host_->mutex);
      if (const auto done=host_->results.find(cache_id);done!=host_->results.end() && done->second.serial==entry.host_job) {
        if (done->second.error.empty()) {
          auto texture=std::make_shared<solid::CanvasTexture>(*entry.texture);
          texture->pixels=std::move(done->second.levels);
          texture->host_reservation=std::move(done->second.reservation);
          entry.texture=std::move(texture);
        } else { error_=done->second.error; entry.host_failed=true; }
        host_->results.erase(done);
        entry.host_job=0;
      }
    }
    if ((host && entry.texture->pixels.empty()) || (entry.texture->pixels.empty() && !entry.texture->external)) {
      ready_=false;continue;
    }
    // The plane is the texel grid's own extent (at most a texel beyond the world rect).
    result.push_back({plane.id,plane.placement,raster.plane_width,raster.plane_height,entry.texture,
        plane.card ? solid::ArtworkRepresentation::spatial_card : solid::ArtworkRepresentation::physical_artwork,plane.participant});
    if (!plane.card && proxy_placement) result.push_back(solid::camera_proxy_plane(result.back(),*proxy_placement));
  }
  std::erase_if(cache_,[&](const auto& entry) {return entry.first.starts_with(layer_prefix) && !used.contains(entry.first);});
  return result;
}
}
