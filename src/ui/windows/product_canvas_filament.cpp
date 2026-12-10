#include "vecto/platform/environment.hpp"
#include "renderer/gltf/layer_participant_resolve.hpp"
#include "renderer/gltf/catcher_shadow_images.hpp"
#include "product_canvas_filament.hpp"
#include "path_tracer_layer_state.hpp"
#include "path_tracer_artwork.hpp"
#include "renderer/skia_layer_3d_sources.hpp"
#include "renderer/skia_layer_3d_body.hpp"
#include "renderer/skia_working_color.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include "renderer/linux/linux_vulkan_devices.hpp"
#include "solid/render/render_budget.hpp"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "renderer/linux/solid_vulkan_interop.hpp"
#include "renderer/gltf/layer_preview.hpp"
#include "renderer/gltf/layer_lens_resolve.hpp"
#include "renderer/skia_render_caches.hpp"
#include "renderer/particles_3d_draw.hpp"
#include "vecto/core/camera_lens.hpp"
#include "renderer/skia_traced_layer.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "solid/render/scene.hpp"
#include "solid/render/canvas_film.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/catcher_outline.hpp"
#include "vecto/core/document.hpp"
#include <QTimer>
#include <QCoreApplication>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <ranges>
#include <span>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
namespace vecto::ui::windows {
namespace {
// Material channel textures reach 8192 pixels (procedural-materials.md MAT-013), more than the
// partitioned 2 GiB default ledger holds: artwork reserves from the canvas device's shared
// ledger (one pool sized to device memory), like the canvas path tracer.
std::shared_ptr<solid::RenderBudget> canvas_artwork_budget() {
  std::string error;
  const auto context = renderer::linux_platform::shared_canvas_context(error);
  if (!context) return std::make_shared<solid::RenderBudget>();
  const auto devices = renderer::find_vulkan_devices(*context->context);
  if (!devices || !devices->render_budget) return std::make_shared<solid::RenderBudget>();
  return context->caches.render_budget(devices->render_budget);
}
}  // namespace
struct FilamentLayerController::Impl final {
  // Null for the non-presenting controller of the playback cache fill: it adopts its
  // bodies into `layer` only and builds them without waiting for the GPU (see pump()).
  renderer::NativeCompositionPresenter* presenter;
  std::function<void(bool)> refresh;std::function<void(const std::string&)> report;
  core::ResourceBudget budget;core::SolidSourceCache sources;
  std::shared_ptr<solid::RenderBudget> artwork_budget=canvas_artwork_budget();
  PathTracerArtwork artwork{[]{}};
  std::shared_ptr<renderer::TracedLayer> layer=std::make_shared<renderer::TracedLayer>();
  struct Entry final {
    core::Layer3DScope scope;PathTracerController::View view;
    std::string failure;unsigned width{},height{};std::unique_ptr<renderer::gltf::LayerPreview> preview;
    renderer::PreparedLayer3DBody body;std::uint64_t generation{};bool deferred{};
    // restart() asked for a new body whatever the revisions say; cleared when its build starts.
    bool rebuild{};
    // The last frame() found nothing of the layer inside its view.
    bool out_of_view{};
    // Deferred until the one-time GPU preparation of the layer's particles finishes: the
    // pipeline compile and splat upload staging (pump() polls these frames, then resubmits).
    std::vector<std::shared_ptr<const core::Particle3DFrame>> awaiting_particles;
    // Render caches every rebuilt body of this layer draws with: its 3D Particle Systems keep
    // their simulation history and images across camera changes and refinement rounds.
    std::shared_ptr<renderer::RenderCaches> caches=std::make_shared<renderer::RenderCaches>();
    std::shared_ptr<solid::SolidFrameInput> input;
    std::unique_ptr<renderer::Layer3DBodyBuilder> builder;
    std::optional<solid::PrimaryRegionInput> pending;
    std::unique_ptr<renderer::gltf::LayerLensResolve> lens;
    renderer::gltf::LayerParticipantResolve* participants{};
    struct RegionProgress final {
      RegionProgress()=default;
      RegionProgress(RegionProgress&&) noexcept=default;
      RegionProgress& operator=(RegionProgress&&) noexcept=default;
      RegionProgress(const RegionProgress&)=delete;
      RegionProgress& operator=(const RegionProgress&)=delete;
      std::uint64_t prefix_revision{},revision{};
      std::vector<std::unique_ptr<renderer::gltf::LayerParticipantResolve>> levels;
      sk_sp<SkImage> image;bool complete{},signed_delta{};
    };
    std::vector<RegionProgress> progress;
    std::size_t region_cursor{},level_cursor{};std::uint64_t prefix_revision{1};
    bool more_samples{};unsigned rounds{};
    std::chrono::steady_clock::time_point began;
    std::function<std::unique_ptr<renderer::Layer3DBodyBuilder>()> replay;
    bool signed_delta{};
    struct PrefixImage final {
      std::shared_ptr<const solid::CanvasTexture> texture;sk_sp<SkImage> image;
      bool matches(const std::shared_ptr<const solid::CanvasTexture>& candidate) const {
        // Body replay copies the texture wrapper to attach its budget reservation.
        // The exported allocation identity survives that copy.
        return candidate && texture && texture->external && texture->external==candidate->external;
      }
    };
    std::vector<PrefixImage> prefix_images;
    unsigned lens_width{},lens_height{};core::EvaluationQuality quality{core::EvaluationQuality::interactive};
    std::vector<renderer::PreparedLayer3DBody> children, published_children;
    // Shadow catchers: their quads under this body's camera (taken at submit), the images
    // of the shown frame's shadow sources, and those images on the quads, which every
    // region the body builder accepts applies (Layer3DBodyBuilder::accept_raster_region).
    std::vector<core::CatcherOutline> catcher_outlines;
    renderer::gltf::CatcherShadowImages shadow_images;
    std::vector<renderer::Layer3DCatcherShadow> shadows;
  };
  std::unordered_map<core::Layer3DKey,Entry,core::Layer3DKeyHash> entries;
  std::vector<std::unique_ptr<renderer::gltf::LayerPreview>> retired;
  std::shared_ptr<bool> alive=std::make_shared<bool>(true);
  std::shared_ptr<std::atomic_bool> queued=std::make_shared<std::atomic_bool>(false);
  std::function<void()> ready_notification(){return [this,token=std::weak_ptr<bool>(alive),flag=queued]{
    if(flag->exchange(true))return;
    QMetaObject::invokeMethod(QCoreApplication::instance(),[this,token,flag]{flag->store(false);if(const auto guard=token.lock();guard && *guard)pump();},Qt::QueuedConnection);
  };}
  QTimer timer;core::Uuid document;std::uint64_t presentation{},generation{};
  std::string error,reported;
  // Non-fatal layer notes (LayerPreview::notice) and the last one passed to `warn`.
  std::function<void(const std::string&)> warn;
  std::string noticed;
  // Render passes, body rounds and finished preparations so far (FilamentLayerController::steps).
  std::uint64_t steps{};
  // FilamentLayerController::set_paused: pump() does nothing meanwhile.
  bool paused{};
  Impl(renderer::NativeCompositionPresenter* p,std::function<void(bool)> r,std::function<void(const std::string&)> e,
      std::size_t budget_bytes)
      : presenter(p),refresh(std::move(r)),report(std::move(e)),budget(budget_bytes) {
    // Filament renders the same body again for any frame: the playback cache may fill with it.
    layer->set_repeatable(true);
    // The owner activates this layer only after a complete replacement is ready
    // (FilamentLayerController::activate), so a renderer switch never shows cards.
    timer.setInterval(8);QObject::connect(&timer,&QTimer::timeout,[this]{pump();});timer.start();
  }
  ~Impl() {
    *alive=false;timer.stop();
  }
  // A whole, current body: nothing deferred, building or refining, and the children it
  // shows are the published ones (the per-layer test of FilamentLayerController::ready).
  bool settled(const Entry& entry) const {
    if(entry.out_of_view) {
      return true;
    }
    if(entry.rebuild || entry.deferred || !entry.awaiting_particles.empty()) {
      return false;
    }
    const bool current=!entry.builder && !entry.more_samples && entry.body.image &&
        entry.body.generation==entry.generation;
    if(entry.width && !current) {
      return false;
    }
    for(const auto& dependency:entry.body.dependencies.children) {
      const auto child=entries.find(dependency.scene.layer.layer);
      if(child==entries.end() || child->second.body.presentation_revision!=dependency.presentation) {
        return false;
      }
    }
    return true;
  }
  void retire(Entry& entry){entry.participants=nullptr;entry.progress.clear();entry.replay={};entry.more_samples=false;entry.lens.reset();entry.prefix_images.clear();entry.builder.reset();entry.pending.reset();entry.input.reset();if(entry.preview){entry.preview->stop();retired.push_back(std::move(entry.preview));}}
  void publish(){
    std::vector<renderer::PreparedLayer3DBody> bodies;
    for(const auto& [key,entry]:entries) {
      (void)key;if(entry.scope.parent_layer || !entry.body.image)continue;
      bodies.push_back(entry.body);
      // Keep the exact child publications used by this completed parent. A newer
      // child may already be rendering without invalidating the displayed body.
      bodies.insert(bodies.end(),entry.published_children.begin(),entry.published_children.end());
    }
    layer->adopt_bodies(std::move(bodies));
    mark_settlement();
  }
  // Tells the presenter which scene the published bodies are complete for (see
  // Layer3DDrawProvider::current_for): frames drawn with them meanwhile stay out of the cache.
  void mark_settlement(){
    const bool complete=error.empty() && std::ranges::all_of(entries,[&](const auto& item){return settled(item.second);});
    layer->set_settled_scene(complete?std::optional<std::uint64_t>(generation):std::nullopt);
  }
  std::shared_ptr<solid::SolidFrameInput> region_frame(const Entry& entry) const {
    auto frame=std::make_shared<solid::SolidFrameInput>(*entry.input);
    frame->primary_region=std::make_shared<const solid::PrimaryRegionInput>(*entry.pending);return frame;
  }
  sk_sp<SkImage> submit_region(Entry& entry,std::shared_ptr<const solid::SolidFrameInput> frame) {
    entry.participants=nullptr;
    auto& region=entry.progress.at(entry.region_cursor-1);
    if(entry.level_cursor>=4)throw std::runtime_error("Participant lens level capacity exceeded");
    if(region.levels.size()<=entry.level_cursor)region.levels.resize(entry.level_cursor+1);
    auto& mean=region.levels[entry.level_cursor++];
    if(renderer::gltf::LayerParticipantResolve::needed(*frame)) {
      if(!mean) {
        std::string context_error;const auto context=renderer::linux_platform::shared_canvas_context(context_error);
        if(!context)throw std::runtime_error("Filament participant context unavailable: "+context_error);
        auto prefix=entry.lens?entry.lens->prefix_image():entry.builder->raster_prefix_image();
        mean=std::make_unique<renderer::gltf::LayerParticipantResolve>(*frame,std::move(prefix),context->context.get(),budget);
      }
      entry.participants=mean.get();entry.signed_delta=true;
      if(mean->complete())return mean->image();
      entry.preview->submit(mean->request());
    } else {
      entry.signed_delta=false;
      // A 3D Particle System merges with this region by depth (particles-3d-gltf.md 4.1):
      // the same Filament pass also returns the nearest surface depth beside the colour.
      if(!entry.lens && entry.builder->pending_particle_depth()) {
        auto wide=std::make_shared<solid::SolidFrameInput>(*frame);wide->region_depth=true;wide->width*=2;frame=std::move(wide);
      }
      entry.preview->submit(std::move(frame));
    }
    return {};
  }
  void note_region(Entry& entry) {
    const auto& region=entry.progress.at(entry.region_cursor-1);
    entry.prefix_revision+=region.revision;
    entry.more_samples|=!region.complete;
    entry.participants=nullptr;entry.lens.reset();entry.pending.reset();
  }
  void replay(Entry& entry) {
    entry.region_cursor=entry.level_cursor=0;entry.prefix_revision=1;entry.more_samples=false;
    entry.builder=entry.replay();
  }
  bool advance(Entry& entry,sk_sp<SkImage> image={}) {
    if(image && entry.participants){entry.participants->accept(image);image=entry.participants->image();}
    for(;;) {
      if(image) {
        if(entry.lens) {
          entry.lens->accept(image);
          if(!entry.lens->complete()) {
            image=submit_region(entry,entry.lens->request(*region_frame(entry)));
            if(!image)return false;
            continue;
          }
          image=entry.lens->image();
        }
        auto& region=entry.progress.at(entry.region_cursor-1);
        region.image=image;region.signed_delta=entry.signed_delta;
        region.complete=std::ranges::all_of(region.levels,[](const auto& mean){return !mean || mean->complete();});
        ++region.revision;
        entry.builder->accept_raster_region(*entry.pending,image,entry.signed_delta,entry.shadows);
        note_region(entry);image.reset();
      }
      entry.prefix_images.clear();entry.pending=entry.builder->advance();
      if(!entry.pending)break;
      if(entry.region_cursor>=entry.scope.regions.size())throw std::runtime_error("Progressive body region capacity exceeded");
      if(entry.progress.size()<=entry.region_cursor)entry.progress.resize(entry.region_cursor+1);
      auto& region=entry.progress[entry.region_cursor++];entry.level_cursor=0;
      // A nonlinear blend/receiver resolves against a specific accumulated prefix.
      // Earlier means changing invalidates downstream means, never their source intent.
      if(region.prefix_revision!=entry.prefix_revision) {
        const auto revision=region.revision;region={};region.revision=revision;
        region.prefix_revision=entry.prefix_revision;
      }
      if(region.complete && region.image) {
        entry.builder->accept_raster_region(*entry.pending,region.image,region.signed_delta,entry.shadows);
        note_region(entry);continue;
      }
      auto frame=region_frame(entry);
      if(core::camera_view_lens(frame->camera)) {
        renderer::gltf::LensReceiverImages receivers;
        for(const auto& prefix:entry.prefix_images)if(prefix.matches(entry.pending->prefix))receivers.prefix=prefix.image;
        std::string context_error;const auto context=renderer::linux_platform::shared_canvas_context(context_error);
        if(!context)throw std::runtime_error("Filament lens context unavailable: "+context_error);
        entry.lens=std::make_unique<renderer::gltf::LayerLensResolve>(*frame,context->context.get(),budget,entry.quality,
            entry.lens_width,entry.lens_height,std::move(receivers));
        if(entry.lens->complete()) {
          image=entry.lens->image();entry.lens.reset();entry.signed_delta=false;continue;
        }
        entry.lens_width=entry.lens->width();entry.lens_height=entry.lens->height();
        image=submit_region(entry,entry.lens->request(*frame));
      } else image=submit_region(entry,std::move(frame));
      if(!image)return false;
    }
    // A particle draw that showed its previous image (its simulation is replaying after an
    // edit) asks for the body again, like an unfinished region: pump() replays it until the
    // particles are current. Without this the layer kept the old particles until a scrub.
    entry.more_samples|=entry.builder->refine_pending();
    entry.body=entry.builder->finish();entry.body.presentation_revision=++presentation;
    entry.published_children=entry.children;entry.builder.reset();++entry.rounds;
    if((entry.rounds==1 || entry.rounds%64==0 || !entry.more_samples) && (vecto::platform::environment_set("VECTO_FILAMENT_ALPHA_COST") || vecto::platform::environment_set("VECTO_FILAMENT_LAYER_TRACE")))
      std::fprintf(stderr,"Filament progressive generation=%llu round=%u first=%d settled=%d elapsed_ms=%.3f\n",
          static_cast<unsigned long long>(entry.generation),entry.rounds,entry.rounds==1,!entry.more_samples,
          std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-entry.began).count());
    return true;
  }
  // The particle frames a layer's body draws: its 3D Particle Systems and Gaussian Splats.
  static std::vector<std::shared_ptr<const core::Particle3DFrame>> particle_frames(const core::Layer3DScope& scope) {
    std::vector<std::shared_ptr<const core::Particle3DFrame>> frames;
    for(const auto& command:scope.body_program)
      if(command.operation==core::Layer3DPaintOperation::draw_particles && command.particles)frames.push_back(command.particles);
    return frames;
  }
  static bool particles_ready(Entry& entry,std::span<const std::shared_ptr<const core::Particle3DFrame>> frames) {
    if(frames.empty())return true;
    std::string context_error;
    const auto context=renderer::linux_platform::shared_canvas_context(context_error);
    // Without a context the body build reports the failure.
    return !context || renderer::particles_3d_ready(*entry.caches,context->context.get(),frames);
  }
  // The shadows of the frame the preview shows: its sources as images (rebuilt only when
  // the sources change) on the quads of this body's camera.
  static void adopt_shadows(Entry& entry) {
    auto sources=entry.preview->catcher_shadows();
    if(sources) {
      std::string context_error;const auto context=renderer::linux_platform::shared_canvas_context(context_error);
      if(!context)throw std::runtime_error("Filament catcher shadow context unavailable: "+context_error);
      entry.shadow_images.update(std::move(sources),context->context.get());
    } else entry.shadow_images.update(nullptr,nullptr);
    entry.shadows=entry.shadow_images.place(entry.catcher_outlines);
  }
  void trace(const char* stage)const{if(vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE"))std::fprintf(stderr,"Filament controller stage=%s at_us=%lld\n",stage,static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));}
  void pump(){
    if(paused) {
      return;
    }
    // The non-presenting controller never waits for the GPU on this (the UI) thread: inside a
    // progressive draw scope a particle draw whose simulation or image is still in work returns
    // its previous image and marks the body provisional (Layer3DBodyBuilder::refine_pending).
    std::optional<renderer::ProgressiveDrawScope> progressive;
    if(!presenter) {
      progressive.emplace();
    }
    bool changed{};
    bool particles_finished{};
    for(auto& [key,entry]:entries) {
      (void)key;
      if(!entry.awaiting_particles.empty() && particles_ready(entry,entry.awaiting_particles)){
        entry.awaiting_particles.clear();particles_finished=true;
      }
    }
    if(particles_finished) {
      ++steps;
    }
    // Resubmit the latest snapshot: the deferred layers now build their bodies.
    if(particles_finished && refresh)refresh(true);
    // A body without raster regions (only particles or flat artwork) has no preview to pump
    // below. The non-presenting controller builds it again here until it settles.
    if(!presenter) {
      for(auto& [key,entry]:entries) {
        (void)key;
        if(entry.preview || entry.builder || !entry.more_samples || !entry.replay) {
          continue;
        }
        try {
          replay(entry);
          changed=advance(entry) || changed;
          ++steps;
        } catch(const std::exception& e) {
          error=e.what();
          entry.failure=e.what();
          entry.body.image.reset();
          retire(entry);
          changed=true;
        }
      }
    }
    for(auto& preview:retired)try{(void)preview->pump();}catch(const std::exception& e){error=e.what();}std::erase_if(retired,[&](const auto& p){
      if(!p->stopped())return false;
      const auto image=p->image();
      return !image || std::ranges::none_of(entries,[&](const auto& item){return item.second.body.image && item.second.body.image->uniqueID()==image->uniqueID();});
    });
    std::string notice;
    for(auto& [key,entry]:entries){(void)key;if(!entry.preview)continue;
      if(auto text=entry.preview->notice();!text.empty())notice=std::move(text);
      try {
        if(!entry.builder && entry.more_samples && entry.replay) {
          replay(entry);
          changed=advance(entry) || changed;
          ++steps;
        }
        if(entry.preview->pump() && entry.preview->ready() && entry.builder && entry.pending) {
          auto image=entry.preview->image();trace("image");
          adopt_shadows(entry);
          changed=advance(entry,std::move(image)) || changed;trace("advanced");
          ++steps;
        }
        if(const auto failure=entry.preview->error();!failure.empty()){error=failure;entry.failure=failure;entry.body.image.reset();retire(entry);changed=true;}
      }catch(const std::exception& e){error=e.what();entry.failure=e.what();entry.body.image.reset();retire(entry);changed=true;}
    }
    if(error!=reported){reported=error;if(!error.empty() && report)report(error);}
    // Non-fatal notes (a coarsened displacement dicing) are said once, when they appear or change.
    if(notice!=noticed){noticed=notice;if(!notice.empty() && warn)warn(notice);}
    if(changed){publish();trace("published");if(refresh)refresh(true);trace("refreshed");}
    else mark_settlement();
  }
  static solid::CanvasFilm stable_film(const solid::CanvasFilm& crop,unsigned width,unsigned height,core::Rect viewport,solid::FilmMapping full,unsigned limit_width,unsigned limit_height){
    const auto fits=[](unsigned have,unsigned need){return have>=need && have<=need*2+128;};
    const auto padded=[](unsigned need,unsigned limit){return std::min(limit,(need+need/4+63)/64*64);};
    // Per axis: a turning silhouette trades width for height without refitting.
    width=std::min(width,limit_width);height=std::min(height,limit_height);
    if(!fits(width,crop.width))width=padded(crop.width,limit_width);
    if(!fits(height,crop.height))height=padded(crop.height,limit_height);
    const auto origin=[](unsigned at,unsigned need,unsigned size,unsigned limit){
      return unsigned(std::clamp(std::int64_t(at)+std::int64_t(need)/2-std::int64_t(size)/2,std::int64_t(0),std::int64_t(limit)-std::int64_t(size)));
    };
    return solid::place_canvas_film(origin(crop.x,crop.width,width,limit_width),origin(crop.y,crop.height,height,limit_height),width,height,viewport,full,limit_width,limit_height);
  }
  static std::string unsupported(const solid::SolidGather&){return {};}

  void submit(const core::EvaluatedScene& scene,const core::Document& sampled,std::span<const PathTracerController::ArtboardView> views){
    // See pump(): the non-presenting controller's body builds never wait for the GPU.
    std::optional<renderer::ProgressiveDrawScope> progressive;
    if(!presenter) {
      progressive.emplace();
    }
    error.clear();generation=scene.generation;
    layer->set_settled_scene(std::nullopt); // Until this scene's bodies are published.

    if(document!=sampled.id()){for(auto& [key,entry]:entries){(void)key;retire(entry);}entries.clear();artwork.clear();document=sampled.id();publish();}
    std::unordered_set<core::Layer3DKey,core::Layer3DKeyHash> live;
    const auto gathers=solid::gather_layers_3d(scene,sampled,{},&sources);
    std::shared_ptr<const renderer::Layer3DSourceIndex> source_index;
    if(gathers.empty())artwork.clear();
    // Evaluation publishes parents before children; prepare descendants first.
    if(scene.layers_3d)for(const auto& scope:scene.layers_3d->layers | std::views::reverse){
      live.insert(scope.key);const auto& gather=gathers.at(scope.key);
      const auto view_it=std::ranges::find(views,scope.key.artboard,&PathTracerController::ArtboardView::artboard);
      const auto reason=unsupported(gather);
      if(!reason.empty()){error="Filament preview cannot yet render "+reason+". Enable Path Tracer for this layer.";if(auto old=entries.find(scope.key);old!=entries.end()){retire(old->second);entries.erase(old);}continue;}
      if(view_it==views.end() || !view_it->view){if(auto old=entries.find(scope.key);old!=entries.end()){retire(old->second);entries.erase(old);}continue;}
      const auto& view=*view_it->view;
      const auto inverse=core::inverse(view.board_to_world);if(!inverse)continue;
      const auto world_at=[&](double x,double y){return view.projection.view_to_world({x/view.projection.device_scale,y/view.projection.device_scale});};
      const auto first=world_at(0,0),last=world_at(view.physical_width,view.physical_height),origin=core::transform_point(*inverse,first);
      const auto across=core::transform_point(*inverse,world_at(view.physical_width,0)),down=core::transform_point(*inverse,world_at(0,view.physical_height));
      const core::Rect viewport{first.x,first.y,last.x-first.x,last.y-first.y};
      const solid::FilmMapping full{across.x-origin.x,down.x-origin.x,origin.x,across.y-origin.y,down.y-origin.y,origin.y};
      auto crop=solid::crop_canvas_film(solid::canvas_layer_bounds(scene,scope,gathers,view.camera,view.board_to_world),viewport,full,view.physical_width,view.physical_height);
      auto [it,inserted]=entries.try_emplace(scope.key);auto& entry=it->second;
      if(!crop.width || !crop.height) {
        retire(entry);entry.body.image.reset();entry.width=entry.height=0;entry.scope=scope;entry.view=view;
        // Nothing of the layer is in view: there is no body to wait for (settled()).
        entry.out_of_view=true;
        continue;
      }
      entry.out_of_view=false;
      // Orbiting or animating changes the projected bounds every frame, and each
      // new extent reallocates the exported target ring. Keep a padded target
      // while the bounds fit and slide its window over the viewport instead.
      crop=stable_film(crop,entry.preview?entry.width:0,entry.preview?entry.height:0,viewport,full,view.physical_width,view.physical_height);
      std::vector<renderer::PreparedLayer3DBody> children;
      bool children_ready=true;
      for(const auto& command:scope.body_program)if(command.operation==core::Layer3DPaintOperation::draw_layer) {
        const auto& child_scope=scene.layers_3d->layers.at(command.index);
        const auto child=entries.find(child_scope.key);
        if(child==entries.end() || !child->second.body.image || !child->second.failure.empty() ||
            child->second.scope.revisions.membership!=child_scope.revisions.membership) {
          children_ready=false;break;
        }
        children.push_back(child->second.body);
        children.insert(children.end(),child->second.published_children.begin(),child->second.published_children.end());
      }
      if(!children_ready){
        if(entry.scope.revisions.membership!=scope.revisions.membership) {
          retire(entry);entry.body.image.reset();entry.scope=scope;
        }
        entry.deferred=true;continue;
      }
      const bool children_changed=children.size()!=entry.children.size() ||
        !std::equal(children.begin(),children.end(),entry.children.begin(),[](const auto& a,const auto& b) {
          return a.key==b.key && a.presentation_revision==b.presentation_revision;
        });
      const auto material_artwork=artwork.material_textures(scene,gather,view.camera,renderer::linux_platform::shared_device_uuid(),false,source_index,artwork_budget,"filament-layer");
      if(!artwork.ready()){entry.failure=artwork.error();error=entry.failure;continue;}
      const bool changed=entry.rebuild || (entry.input && entry.input->material_artwork!=material_artwork) || children_changed || inserted || (!entry.input && entry.failure.empty()) || !same_view(entry.view,view) || !same_layer_transport(entry.scope.revisions,scope.revisions) ||
        entry.scope.revisions.composition!=scope.revisions.composition || entry.scope.revisions.body_appearance!=scope.revisions.body_appearance;
      if(!changed){entry.deferred=false;if(!entry.failure.empty())error=entry.failure;continue;}
      if(vecto::platform::environment_set("VECTO_FILAMENT_PAINT_TRACE"))std::fprintf(stderr,
          "Filament paint invalidation children=%d inserted=%d input=%d view=%d membership=%d geometry=%d artwork=%d transport=%d composition=%d body=%d\n",
          children_changed,inserted,!entry.input,!same_view(entry.view,view),entry.scope.revisions.membership!=scope.revisions.membership,
          entry.scope.revisions.geometry!=scope.revisions.geometry,entry.scope.revisions.artwork!=scope.revisions.artwork,
          entry.scope.revisions.transport!=scope.revisions.transport,entry.scope.revisions.composition!=scope.revisions.composition,
          entry.scope.revisions.body_appearance!=scope.revisions.body_appearance);
      // Finish a whole body before accepting another sampled pose. Replacing the
      // builder on every playback tick also supersedes its GPU request, starving
      // publication whenever evaluation runs ahead of rendering. Completion pumps
      // refresh(true), which resubmits the latest editor snapshot (no frame queue).
      // Membership edits must still discard obsolete/hidden participants promptly.
      if(entry.builder && entry.scope.revisions.membership==scope.revisions.membership) {
        entry.deferred=true;continue;
      }
      // The first use of 3D Particle Systems or Gaussian Splats compiles their GPU pipelines (many
      // seconds after installing or updating Vecto, announced by the canvas toast), and each
      // capture stages its upload. Both run on workers; the layer keeps its previous body until
      // they finish instead of building one whose draw would wait for them on this (the UI) thread.
      if(auto frames=particle_frames(scope);!particles_ready(entry,frames)) {
        entry.deferred=true;entry.awaiting_particles=std::move(frames);continue;
      }
      entry.awaiting_particles.clear();
      entry.deferred=false;
      entry.rebuild=false;
      entry.failure.clear();
      std::vector<solid::SolidArtworkPlane> planes;
      if(!gather.cards.empty()) try {
        const auto device=renderer::linux_platform::shared_device_uuid();
        if(!device || !renderer::linux_platform::external_interop_available())
          throw std::runtime_error("Filament artwork cards require GPU texture interop");
        if(!source_index)source_index=renderer::index_layer_3d_sources(scene,artwork_budget);
        // The shared artwork producer also creates physical/camera-proxy planes
        // for flat paint. Raster flat paint belongs exclusively to the body builder;
        // request only actual spatial cards, retaining their original participant IDs.
        auto card_sources=gather;card_sources.artwork_items.clear();
        planes=artwork.planes(scene,card_sources,view.camera,device,false,source_index);
        if(!artwork.ready())
          entry.failure=artwork.error().empty()?"Filament artwork card texture is unavailable":artwork.error();
      } catch(const std::exception& e) {entry.failure=e.what();}
      if(!entry.failure.empty()) {
        error=entry.failure;entry.body.image.reset();retire(entry);entry.scope=scope;entry.view=view;continue;
      }
      if(!entry.preview && !scope.regions.empty())try{entry.preview=std::make_unique<renderer::gltf::LayerPreview>(crop.width,crop.height,budget,ready_notification());}
      catch(const std::exception& e){entry.failure=e.what();entry.scope=scope;entry.view=view;entry.body.image.reset();throw;}
      if(entry.scope.revisions.membership!=scope.revisions.membership)entry.body.image.reset();
      entry.width=crop.width;entry.height=crop.height;entry.scope=scope;entry.view=view;entry.quality=scene.quality;
      // Under the camera this body's frames are submitted with, so shadows match the body.
      entry.catcher_outlines=gather.catchers.empty()?std::vector<core::CatcherOutline>{}:core::catcher_outlines(sampled,scope.key.artboard,view.camera);
      entry.shadows=entry.shadow_images.place(entry.catcher_outlines);
      auto input=std::make_shared<solid::SolidFrameInput>(solid::gathered_input(gather));input->camera=view.camera;input->film=crop.mapping;input->width=crop.width;input->height=crop.height;input->generation=++entry.generation;input->artwork=std::move(planes);input->material_artwork=material_artwork;
      if(const auto* board=sampled.find_artboard(scope.key.artboard)){input->artboard_width=board->width;input->artboard_height=board->height;}
      try {
      input->primary_program=std::make_shared<const solid::PrimaryCompositionProgram>(solid::compile_primary_composition(scope,gather));
      if(!source_index)source_index=renderer::index_layer_3d_sources(scene,artwork_budget);
      auto source_set=std::make_shared<const renderer::Layer3DSourceSet>(renderer::prepare_layer_3d_sources(source_index,scope));
      std::string context_error;const auto context=renderer::linux_platform::shared_canvas_context(context_error);
      if(!context)throw std::runtime_error("Filament body context unavailable: "+context_error);
      entry.participants=nullptr;entry.progress.clear();entry.rounds=0;entry.began=std::chrono::steady_clock::now();entry.lens.reset();entry.pending.reset();entry.input=std::move(input);entry.children=std::move(children);
      renderer::Layer3DPrefixExport exporter;
      // Nonlinear participants resolve against the accumulated prefix (LayerParticipantResolve).
      const bool prefix_required=std::ranges::any_of(gather.primary_participants,[](const auto& participant){
        return participant.id.kind!=core::Layer3DParticipantKind::catcher && (participant.blend!=core::BlendMode::normal ||
            (participant.id.kind!=core::Layer3DParticipantKind::artwork && participant.opacity!=1));
      });
      if(prefix_required) {
        const auto device=renderer::linux_platform::shared_device_uuid();
        if(!device || !renderer::linux_platform::external_interop_available())throw std::runtime_error("Filament participant composition requires GPU prefix interop");
        exporter=[device=*device,&entry](const auto& image,auto space){
          if(entry.prefix_images.size()>=2)throw std::runtime_error("Receiver prefix snapshot capacity exceeded");
          auto texture=renderer::export_layer_3d_prefix(image,space,device);entry.prefix_images.push_back({texture,image});return texture;
        };
      }
      entry.replay=[this,&entry,source_set,context,world=crop.world,mapping=crop.mapping,exporter=std::move(exporter),prefix_required]{
        auto surface=SkSurfaces::RenderTarget(context->context.get(),skgpu::Budgeted::kYes,renderer::working_info(entry.width,entry.height));
        auto builder=std::make_unique<renderer::Layer3DBodyBuilder>(source_set,entry.scope,entry.input->primary_program,
            std::move(surface),world,entry.generation,1,1,exporter,mapping,
            entry.children,entry.generation,artwork_budget,renderer::Layer3DRegionMode::raster_foreground,entry.input->camera,prefix_required,
            entry.caches);
        builder->particle_solids(entry.input->objects);
        return builder;
      };
      replay(entry);
      (void)advance(entry);
      } catch(const std::exception& e) {error=e.what();entry.failure=e.what();entry.body.image.reset();retire(entry);}
    }
    std::erase_if(entries,[&](auto& item){if(live.contains(item.first))return false;retire(item.second);return true;});publish();pump();
  }
};
namespace {
// Bounds the viewport controller's render targets.
constexpr std::size_t kViewportBudgetBytes=4ULL<<30;
}
FilamentLayerController::FilamentLayerController(renderer::NativeCompositionPresenter& p,std::function<void(bool)> r,std::function<void(const std::string&)> e,
    std::function<void(const std::string&)> notice)
    : impl_(std::make_unique<Impl>(&p,std::move(r),std::move(e),kViewportBudgetBytes)) {
  impl_->warn=std::move(notice);
}
FilamentLayerController::FilamentLayerController(std::function<void(bool)> refresh,
    std::function<void(const std::string&)> report, std::size_t budget_bytes)
    : impl_(std::make_unique<Impl>(nullptr, std::move(refresh), std::move(report), budget_bytes)) {}
FilamentLayerController::~FilamentLayerController()=default;
renderer::Layer3DDrawProvider FilamentLayerController::provider() const noexcept {
  return impl_->layer->provider();
}
bool FilamentLayerController::failed() const noexcept {
  return !impl_->error.empty();
}
bool FilamentLayerController::settled() const {
  if (!impl_->error.empty()) {
    return false;
  }
  return std::ranges::all_of(impl_->entries, [&](const auto& item) {
    return impl_->settled(item.second);
  });
}
std::uint64_t FilamentLayerController::steps() const noexcept {
  return impl_->steps;
}
void FilamentLayerController::set_paused(bool paused) noexcept {
  impl_->paused = paused;
}
std::optional<FilamentLayerController::LedgerBytes> FilamentLayerController::ledger_bytes() {
  std::string context_error;
  const auto context = renderer::linux_platform::shared_canvas_context(context_error);
  if (!context || !context->context) {
    return std::nullopt;
  }
  const auto gpu = renderer::find_vulkan_devices(*context->context);
  if (!gpu || !gpu->render_budget) {
    return std::nullopt;
  }
  const auto usage = gpu->render_budget->usage();
  return LedgerBytes{gpu->render_budget->bytes(), usage[static_cast<unsigned>(solid::RenderAllocation::bodies)]};
}
void FilamentLayerController::activate() {
  if (impl_->presenter) {
    impl_->presenter->set_traced_layer(impl_->layer);
  }
}
void FilamentLayerController::restart() {
  for (auto& [key, entry] : impl_->entries) {
    (void)key;
    entry.rebuild = true;
  }
}
const core::EvaluatedScene& FilamentLayerController::frame(const core::EvaluatedScene& scene,const core::Document& sampled,std::span<const PathTracerController::ArtboardView> views){
  // A playback cache frame shown from its image (Full Frames) carries interaction data only:
  // its items have no pixels to build 3D Layers from, and its image already holds them.
  if(scene.playback_image)return scene;
  try{impl_->submit(scene,sampled,views);}catch(const std::exception& e){impl_->error=e.what();if(impl_->report)impl_->report(impl_->error);}return scene;}
bool FilamentLayerController::ready(const core::EvaluatedScene& scene,bool settled)const{
  if(!impl_->error.empty() || impl_->generation!=scene.generation || !scene.layers_3d || scene.layers_3d->layers.empty())return false;
  for(const auto& scope:scene.layers_3d->layers) {
    const auto found=impl_->entries.find(scope.key);if(found==impl_->entries.end())return false;
    const auto& entry=found->second;
    if(entry.deferred || (entry.width && ((settled && (entry.builder || entry.more_samples)) || !entry.body.image || entry.body.generation!=entry.generation)))return false;
    // Completion schedules a fresh submit. Until it runs, a parent can still
    // display the previous child snapshot even though both builders are idle.
    for(const auto& dependency:entry.body.dependencies.children) {
      const auto child=impl_->entries.find(dependency.scene.layer.layer);
      if(child==impl_->entries.end() || child->second.body.presentation_revision!=dependency.presentation)return false;
    }
  }
  return true;
}
std::string FilamentLayerController::message()const{return impl_->error.empty()?"Filament · shared 3D Layer preview":impl_->error;}
}
