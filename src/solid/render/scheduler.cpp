#include "vecto/platform/environment.hpp"
#include "scheduler.hpp"
#include "environment_cache.hpp"
#include "interaction_quality.hpp"
#include "solid_scene_cache.hpp"
#include "render_budget.hpp"
#include "layer_render_state.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include "external_handle.hpp"

namespace vecto::solid {
namespace {
// The most samples one idle GPU batch may trace; the batch budget usually binds first.
constexpr unsigned kMaxBatchSamples=16;
// How often a settled film checks for a dicing still being planned for its view (SG-007).
constexpr auto kDicingPoll=std::chrono::milliseconds(16);
// A keyed film's finest divisor: the canvas's Preview Resolution, else full resolution.
// The NVIDIA tracer accepts only 1, 2 and 4; unkeyed films always end at full resolution.
unsigned film_floor(const SolidFrameInput& input) {
  if (!input.identity) return 1;
  const auto divisor=input.settings.minimum_divisor;
  return divisor>=4 ? 4u : divisor>=2 ? 2u : 1u;
}
}
double monotonic_seconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
PresentRing::~PresentRing() {
  for (const auto& slot:handles)
    for (const int handle:{slot.memory_fd,slot.ready_fd,slot.released_fd}) close_external_handle(handle);
}
Scheduler::Scheduler(std::size_t memory) : Scheduler(std::make_shared<RenderBudget>(memory)) {}
Scheduler::Scheduler(std::shared_ptr<RenderBudget> budget)
    : budget_(std::move(budget)), worker_([this] { run(); }) {}
Scheduler::~Scheduler() { stop(); }
void Scheduler::stop() {
  { std::lock_guard lock(mutex_); stopping_=true; }
  condition_.notify_all();
  if (worker_.joinable()) worker_.join();
}
void Scheduler::submit(SolidFrameInput request) {
  submit_request(std::move(request),true);
}
void Scheduler::submit_request(SolidFrameInput request, bool render) {
  if (!request.width || !request.height) throw std::runtime_error("Invalid path tracer film dimensions");
  bind_frame_identity(request);
  {
    std::lock_guard lock(mutex_);
    if (request.identity) {
      const auto& scene=request.identity->film.scene;
      if (const auto previous=requests_.status(scene.layer); previous && previous->scene!=scene &&
          (scene.retirement>previous->scene.retirement ||
           (scene.retirement==previous->scene.retirement && scene.generation>=previous->scene.generation)))
        retired_scenes_.push_back(previous->scene);
    }
    if (!requests_.submit(std::move(request),render)) return;
    const auto retired=requests_.take_retired_films();
    retired_films_.insert(retired_films_.end(),retired.begin(),retired.end());
  }
  condition_.notify_one();
}
void Scheduler::submit_layer(SolidFrameInput request) {
  bind_frame_identity(request);
  if (!request.identity) throw std::invalid_argument("Layer submission has no layer identity");
  const bool render=bool(request.primary_region);
  submit_request(std::move(request),render);
}
bool Scheduler::update_region(const LayerRenderKey& key, PrimaryRegionInput region) {
  bool accepted{};
  {std::lock_guard lock(mutex_);accepted=requests_.update_region(key,std::move(region));
    const auto retired=requests_.take_retired_films();
    retired_films_.insert(retired_films_.end(),retired.begin(),retired.end());}
  if (accepted) condition_.notify_one();
  return accepted;
}
void Scheduler::suspend(const LayerRenderKey& key, bool suspended) {
  {std::lock_guard lock(mutex_);requests_.suspend(key,suspended);}
  condition_.notify_one();changed();
}
void Scheduler::retire(const LayerRenderKey& key, std::uint64_t retirement) {
  {
    std::lock_guard lock(mutex_);
    if (const auto previous=requests_.status(key); previous && retirement>=previous->scene.retirement)
      retired_scenes_.push_back(previous->scene);
    requests_.retire(key,retirement);
  }
  condition_.notify_one();changed();
}
std::optional<LayerRenderStatus> Scheduler::status(const LayerRenderKey& key) const {
  std::lock_guard lock(mutex_);
  auto result=requests_.status(key);
  if (result && vecto::platform::environment_set("VECTO_SOLID_LATENCY_TRACE")) {
    result->message+=" [queue pending="+std::to_string(bool(requests_.pending))+
        " completed="+std::to_string(completed_.size())+" unpresented="+std::to_string(unpresented_)+
        " offered="+std::to_string(offered_.size())+" ring="+std::to_string(ring_ ? ring_->id : 0)+"]";
  }
  return result;
}
std::vector<unsigned> Scheduler::set_ring(std::shared_ptr<const PresentRing> ring) {
  std::vector<unsigned> revoked;
  {
    std::lock_guard lock(mutex_);
    revoked.swap(offered_);
    ring_=std::move(ring);
  }
  condition_.notify_one();
  return revoked;
}
void Scheduler::offer(std::uint64_t ring, unsigned slot) {
  {
    std::lock_guard lock(mutex_);
    if (!ring_ || ring_->id!=ring || slot>=ring_->handles.size() || std::ranges::find(offered_,slot)!=offered_.end()) return;
    offered_.push_back(slot);
  }
  condition_.notify_one();
}
Scheduler::Take Scheduler::take(PresentedFrame& frame, std::vector<RingSlot>& lost) {
  std::unique_lock lock(mutex_,std::try_to_lock);
  if (!lock) return Take::busy;
  lost.insert(lost.end(),lost_.begin(),lost_.end()); lost_.clear();
  if (completed_.empty()) return Take::none;
  frame=std::move(completed_.front());completed_.pop_front();
  ready_=completed_.size()>=8;
  const auto handed=monotonic_seconds();
  auto& stats=frame.stats;
  stats.input_age_ms=(handed-stats.input_seconds)*1000;
  stats.admission_to_handoff_ms=(handed-stats.admitted_seconds)*1000;
  stats.completion_to_handoff_ms=(handed-stats.completed_seconds)*1000;
  stats.newest_pending_age_ms=requests_.pending ? (handed-requests_.pending->input_seconds)*1000 : 0;
  lock.unlock(); condition_.notify_one();
  return Take::frame;
}
void Scheduler::set_ready_callback(std::function<void()> ready) {
  std::lock_guard lock(mutex_); ready_callback_=std::move(ready);
}
void Scheduler::changed() {
  std::function<void()> notify;
  { std::lock_guard lock(mutex_); notify=ready_callback_; }
  if (notify) notify();
}
std::string Scheduler::error() const { std::lock_guard lock(mutex_); return error_; }
std::string Scheduler::scene_error() const { std::lock_guard lock(mutex_); return scene_error_; }
std::string Scheduler::status() const { std::lock_guard lock(mutex_); return status_; }
std::string Scheduler::environment_error() const { std::lock_guard lock(mutex_); return environment_error_; }
void Scheduler::run() {
  // Worker-owned backends and ring imports: nothing below is shared with the UI.
  std::unique_ptr<GpuRenderer> gpu;
  std::unique_ptr<CpuRenderer> cpu,parked_cpu;
  std::unique_ptr<GpuRenderer> parked_gpu;
  std::vector<DisplayPixel> cpu_pixels;
  struct RingImports {
    std::shared_ptr<const PresentRing> ring;
    std::vector<GpuRenderer::ImportedImage> images;
    std::vector<CUexternalSemaphore> ready, released;
  } imports;
  std::uint64_t failed_ring{};
  const auto release_imports=[&] {
    auto* owner=gpu ? gpu.get() : parked_gpu.get();
    if (owner) {
      for (auto& image:imports.images) try { owner->release_image(image); } catch (const std::exception&) {}
      for (auto* list:{&imports.ready,&imports.released})
        for (auto semaphore:*list) if (semaphore) try { owner->release_semaphore(semaphore); } catch (const std::exception&) {}
    }
    imports={};
  };
  // Replacing or retiring the NVIDIA renderer: its imports die with its context.
  const auto drop_gpu=[&] { release_imports(); gpu.reset();parked_gpu.reset(); };
  const auto set_status=[this](std::string status) {
    { std::lock_guard lock(mutex_); if (status_==status) return; status_=std::move(status); }
    changed();
  };
  try {
    SolidFrameInput current{};
    SolidSceneCache scenes(std::size_t(256)<<20,kSolidTolerance,budget_);
    std::unordered_map<RenderFilmKey,CompositionDependencies,RenderFilmKeyHash> compositions;
    LayerRenderStates films;
    std::unordered_map<RenderSceneKey,std::string,RenderSceneKeyHash> gpu_errors;
    bool prefix_changed{};
    EnvironmentCache environments;
    RayCamera camera;
    bool have_scene=false,active=false,first_image=false,refined=false,cpu_sample_in_progress=false,published=false;
    auto selected=PreviewDevice::automatic;
    std::string fallback,filter_error;
    unsigned samples=0,divisor=1;
    double sample_ms=0; // The last GPU batch's cost per sample.
    SamplingProgress progress;
    double admitted_seconds{},sample_started{},cpu_batch_peak{};
    double backend_initialization_ms{};
    unsigned cpu_cancellations{};
    double cpu_last_cancel_ms{};
    FrameStats work,published_stats;
    // A published image can wait for a slot while a newer request is admitted.
    std::shared_ptr<const SolidFrameCompletion> published_completion;
    InteractionQuality quality;
    // Each edit is a new film: it starts from its layer's measured trace and filter costs.
    struct LayerCost { InteractionQuality trace; DenoiseCadence filter; unsigned width{},height{}; };
    std::unordered_map<LayerRenderKey,LayerCost,LayerRenderKeyHash> layer_costs;
    const auto layer_cost=[&]() -> LayerCost& {
      auto& cost=layer_costs[current.identity->film.scene.layer];
      if (cost.width!=current.width || cost.height!=current.height) cost={{},{},current.width,current.height};
      return cost;
    };
    DenoiseCadence cadence;
    const auto cpu_status=[&](const std::string& filter) {
      return "CPU / Embree · "+std::to_string(cpu->threads())+" threads · "+filter+
          (fallback.empty() ? std::string{} : " · fallback: "+fallback);
    };
    const auto reset_cpu=[&] {
      cpu_sample_in_progress=false;
      const auto [w,h]=preview_dimensions(current.width,current.height,divisor);
      if (current.identity) {
        cpu->select_scene(current.identity->film.scene,scenes.scene());
        cpu->select_film(current.identity->film,camera,w,h,divisor,current.settings.sampling,current.settings.denoise);
      } else cpu->reset(camera,w,h,divisor,current.settings.sampling,current.settings.denoise);
      progress=cpu->sampling_progress();
    };
    // Displacement detail coarsened to fit memory (SG-007 "Memory bound"): said once, when the
    // note appears or changes.
    std::string displacement_note;
    const auto show_displacement_note=[&] {
      auto note=gpu ? gpu->displacement_note() : cpu ? cpu->displacement_note() : std::string{};
      if (note==displacement_note) return;
      displacement_note=std::move(note);
      if (displacement_note.empty()) return;
      if (gpu) set_status("NVIDIA / OptiX · "+gpu->device_name()+" · "+displacement_note);
      else set_status(cpu_status(displacement_note));
    };
    const auto start_cpu=[&](std::string reason) {
      fallback=std::move(reason);
      set_status("Starting CPU / Embree"+(fallback.empty() ? std::string{} : " · fallback: "+fallback));
      // Park the shared GPU context on this worker. A published NVIDIA frame
      // not yet presented is dropped; the affected layer keeps its adopted body.
      if (gpu) parked_gpu=std::move(gpu);
      published=false;
      if (current.identity && !fallback.empty()) gpu_errors[current.identity->film.scene]=fallback;
      { std::lock_guard lock(mutex_); unpresented_=false; }
      if (!cpu) cpu=std::move(parked_cpu);
      if (!cpu) cpu=std::make_unique<CpuRenderer>(scenes.scene());
      else if (!current.identity) cpu->update_scene(scenes.scene());
      divisor=current.identity ? film_floor(current) : 8;samples=0;first_image=false;refined=false;cpu_batch_peak=0;filter_error.clear();
      cadence=DenoiseCadence{};
      reset_cpu();
      sample_started=monotonic_seconds();
      set_status(cpu_status(current.settings.denoise ? "unfiltered · progressive OIDN 2.5.1" : "unfiltered · denoising off"));
    };
    // Imports `ring` into the NVIDIA renderer (duplicated descriptors), once per ring.
    const auto import_ring = [&](const std::shared_ptr<const PresentRing>& ring) {
      if (imports.ring == ring) return;
      release_imports();
      imports.images.reserve(ring->handles.size());
      imports.ready.reserve(ring->handles.size());
      imports.released.reserve(ring->handles.size());
      imports.ring = ring;
      const auto duplicate = [](int handle) {
        return duplicate_external_handle(handle, "presentation handle unavailable");
      };
      for (const auto& slot : ring->handles) {
        int fd = duplicate(slot.memory_fd);
        try {
          imports.images.push_back(gpu->import_image(
              fd, slot.bytes, slot.dedicated, ring->width, ring->height));
        } catch (...) {
          close_external_handle(fd);
          throw;
        }
        for (auto [source, list] : {std::pair{slot.ready_fd, &imports.ready},
                                   std::pair{slot.released_fd, &imports.released}}) {
          fd = duplicate(source);
          try {
            list->push_back(gpu->import_semaphore(fd));
          } catch (...) {
            close_external_handle(fd);
            throw;
          }
        }
      }
    };
    // Hands the newest published NVIDIA frame to the canvas once it took the previous
    // one: into an offered slot of a ring on this device, else as host pixels. A slot
    // is reported written only after its ready signal was submitted.
    const auto present_gpu=[&] {
      if (!gpu || !published) return;
      std::shared_ptr<const PresentRing> ring;
      std::optional<unsigned> slot;
      const auto [width,height]=gpu->published_size();
      {
        std::lock_guard lock(mutex_);
        if (ready_) { unpresented_=true; return; }
        ring=ring_;
        if (ring && (ring->id==failed_ring || ring->device_uuid!=gpu->device_uuid() ||
                     ring->width<width || ring->height<height)) ring.reset();
        if (ring) {
          if (offered_.empty()) { unpresented_=true; return; } // The presenter releases one soon.
          slot=offered_.front(); offered_.erase(offered_.begin());
        }
        unpresented_=false;
      }
      PresentedFrame frame;
      frame.stats=published_stats;
      frame.completion=published_completion;
      std::optional<RingSlot> lost;
      const auto started=monotonic_seconds();
      if (slot) {
        try {
          import_ring(ring);
          (void)gpu->present_into(imports.images[*slot].array,ring->width,ring->height,
                                  imports.released[*slot],imports.ready[*slot]);
          frame.written=RingSlot{ring->id,*slot};
        } catch (const std::exception& e) {
          // The slot's semaphores are in an unknown state: the canvas retires it and
          // this ring presents through host memory from now on.
          lost=RingSlot{ring->id,*slot};failed_ring=ring->id;release_imports();
          fallback=std::string("GPU interop failed: ")+e.what();
        }
      }
      if (!frame.written) {
        const auto [host_width,host_height]=gpu->published_size();
        frame.reservation=budget_->reserve(RenderAllocation::staging,
            std::size_t(host_width)*host_height*sizeof(DisplayPixel));
        gpu->present_host(frame.host);
      }
      frame.stats.present_ms=(monotonic_seconds()-started)*1000;
      {
        std::lock_guard lock(mutex_);
        if (lost) lost_.push_back(*lost);
        completed_.push_back(std::move(frame));ready_=completed_.size()>=8;
      }
      changed();
    };
    // Displacement (SG-007): a dicing planned off the worker for a settled film's view. The film
    // wakes when it is ready instead of keeping the previous view's dicing.
    const auto settled_dicing=[&] {
      if (active || !first_image) return DicingState::none;
      return cpu ? cpu->dicing_state() : gpu ? gpu->dicing_state() : DicingState::none;
    };
    for (;;) {
      bool admitted=false,present_only=false;
      std::vector<RenderSceneKey> retired;
      std::vector<RenderFilmKey> retired_films;
      const auto dicing=settled_dicing();
      {
        std::unique_lock lock(mutex_);
        // Bound queued CPU completions. NVIDIA snapshots may keep sampling while
        // the canvas adopts them, then present once a staging slot is offered.
        const bool continuous=gpu && !cpu;
        const auto wake=[&] {return stopping_ || !retired_films_.empty() || !retired_scenes_.empty() || (active && !requests_.accepts(current)) ||
            ((!ready_ || continuous) && ((requests_.pending && !unpresented_) || active)) ||
            (unpresented_ && !ready_ && (!offered_.empty() || !ring_));};
        const auto take_dicing=[&](DicingState state) {
          return state==DicingState::ready && (!ready_ || continuous) && !unpresented_ && requests_.accepts(current);
        };
        if (dicing==DicingState::planning) condition_.wait_for(lock,kDicingPoll,wake);
        else condition_.wait(lock,[&] {return wake() || take_dicing(dicing);});
        if (stopping_) return;
        retired.swap(retired_scenes_);retired_films.swap(retired_films_);
        if (active && !requests_.accepts(current)) active=false;
        // While the current layer is under input, other layers' refinement waits: one of
        // their batches would delay this layer's next pose by a whole sample. They keep
        // their last image and resume once the input pauses.
        const bool other_waits=active && current.identity && requests_.pending && requests_.pending->identity &&
            requests_.pending->identity->film.scene.layer!=current.identity->film.scene.layer &&
            monotonic_seconds()-current.input_seconds<InteractionQuality::idle_seconds &&
            films.film(requests_.pending->identity->film).samples>0;
        // Keyed films yield after each bounded CPU slice, including partial samples.
        // The legacy unkeyed path completes one coarse image before another edit.
        if (requests_.pending && !other_waits && (!ready_ || continuous) && !unpresented_ &&
            (current.identity || !cpu || first_image || !active || requests_.pending->device!=current.device ||
            requests_.pending->width!=current.width || requests_.pending->height!=current.height)) {
          if (requests_.pending->width!=current.width || requests_.pending->height!=current.height) quality=InteractionQuality{};
          if (current.identity) films.film(current.identity->film)={cadence,filter_error,refined,cpu_sample_in_progress,samples};
          if (active) requests_.resume(current);
          current=std::move(*requests_.pending);requests_.advance();samples=0;refined=false;first_image=false;
          cadence.reset();filter_error.clear();
          if (current.identity) {
            const auto& saved=films.film(current.identity->film);
            cadence=saved.cadence;filter_error=saved.filter_error;refined=saved.refined;cpu_sample_in_progress=saved.partial_sample;
            if (!saved.samples) {cadence=layer_cost().filter;cadence.reset();}
          }
          admitted_seconds=monotonic_seconds();admitted=true;active=true;work={};
        }
        // The settled film takes its finished dicing below (the exhausted-film refresh).
        if (!admitted && !active &&
            take_dicing(dicing==DicingState::planning ? settled_dicing() : dicing)) active=true;
        present_only=!admitted && !active && unpresented_ && !ready_;
      }
      for (const auto& key:retired_films) {
        if (cpu) cpu->release_film(key);
        if (parked_cpu) parked_cpu->release_film(key);
        if (gpu) gpu->release_film(key);
        if (parked_gpu) parked_gpu->release_film(key);
        compositions.erase(key);films.release(key);
      }
      const auto retire_scenes=[&] {
        for (const auto& key:retired) {
          films.retire(key);gpu_errors.erase(key);
          if (cpu) cpu->release_scene(key);
          if (gpu) gpu->release_scene(key);
          if (parked_cpu) parked_cpu->release_scene(key);
          if (parked_gpu) parked_gpu->release_scene(key);
          std::erase_if(compositions,[&](const auto& value) {return value.first.scene==key;});
        }
        retired.clear();
      };
      // A successor binds shared immutable textures before the old pose retires.
      // Otherwise every animation frame destroys and reuploads the same source maps.
      // Deletion without a successor still releases immediately; films retired above
      // never survive to consume another frame's rendering budget.
      if (!admitted) retire_scenes();
      if (present_only) {
        try { present_gpu(); } catch (const std::exception& e) { start_cpu(e.what()); }
        continue;
      }
      if (admitted) {
        bool scene_changed=false;
        const auto started=monotonic_seconds();
        try {
          // The environment decodes here, on the worker, once per source and space.
          environments.resolve(current);
          bool environment_changed=false;
          {
            std::lock_guard lock(mutex_);
            environment_changed=environment_error_!=environments.error();
            environment_error_=environments.error();
          }
          if (environment_changed) changed();
          scene_changed=scenes.update(current).any() || !have_scene;
          if (current.objects.empty() && current.catchers.empty() && !current.primary_region &&
              !has_batch_instances(current))
            throw std::runtime_error("No 3D objects or shadow catchers to trace");
          camera=scenes.ray_camera(current.camera,current.film);
        } catch (const std::exception& e) {
          {std::lock_guard lock(mutex_);scene_error_=std::string("Stale path tracer frame: ")+e.what();
            requests_.completed(current,0,scene_error_);}
          retire_scenes();active=false;changed();continue;
        }
        work.mesh_build_ms=(monotonic_seconds()-started)*1000;
        work.mesh_rebuilds=scenes.stats().mesh_builds;work.basis_rebuilds=scenes.stats().basis_builds;
        work.cached_mesh_bytes=scenes.stats().cached_bytes;
        have_scene=true;
        bool had_scene_error=false;
        {std::lock_guard lock(mutex_);had_scene_error=!scene_error_.empty();scene_error_.clear();}
        if (had_scene_error) changed();
        const auto upload_started=monotonic_seconds();
        const auto failed=current.identity ? gpu_errors.find(current.identity->film.scene) : gpu_errors.end();
        const bool wants_cpu=current.device==PreviewDevice::cpu || failed!=gpu_errors.end();
        const bool device_changed=(!gpu && !cpu) || selected!=current.device || (wants_cpu ? !cpu : !gpu);
        try {
          if (device_changed) {
            published=false;
            fallback.clear();quality=InteractionQuality{};
            cadence=DenoiseCadence{};
            selected=current.device;
            if (wants_cpu) start_cpu(failed==gpu_errors.end() ? std::string{} : failed->second);
            else {
              set_status("Initializing NVIDIA / OptiX…");
              if (cpu) parked_cpu=std::move(cpu);
              gpu=std::move(parked_gpu);
              if (!gpu) gpu=std::make_unique<GpuRenderer>(scenes.scene(),current.width,current.height,current.device_uuid);
              failed_ring=0;divisor=1;
              set_status("NVIDIA / OptiX · "+gpu->device_name()+(current.settings.denoise ? "" : " · denoising off"));
            }
          } else if (scene_changed && !current.identity) {
            if (gpu) gpu->update_scene(scenes.scene()); else cpu->update_scene(scenes.scene());
          }
          if (current.identity) {
            const auto& key=current.identity->film;
            const auto previous=compositions.find(key);
            prefix_changed=previous!=compositions.end() && previous->second!=current.identity->composition;
            if (prefix_changed) {
              refined=false;cadence.reset();
            }
            compositions.insert_or_assign(key,current.identity->composition);
            if (gpu) {
              gpu->select_scene(key.scene,scenes.scene());
              gpu->select_film(key,camera,current.width,current.height,current.settings.sampling,current.settings.denoise);
              samples=gpu->samples();divisor=gpu->resolution_divisor();progress=gpu->sampling_progress();
            } else cpu->select_scene(key.scene,scenes.scene());
          } else if (gpu) gpu->resize(current.width,current.height,current.settings.denoise);
          if (gpu) set_status("NVIDIA / OptiX · "+gpu->device_name()+(current.settings.denoise ? "" : " · denoising off"));
        } catch (const RenderBudgetExceeded& e) {
          {std::lock_guard lock(mutex_);requests_.completed(current,samples,e.what());}
          retire_scenes();active=false;changed();continue;
        } catch (const std::exception& e) {
          if (selected==PreviewDevice::cpu || cpu) {
            {std::lock_guard lock(mutex_);requests_.completed(current,samples,e.what());scene_error_=e.what();}
            retire_scenes();active=false;changed();continue;
          }
          try {start_cpu(e.what());}
          catch (const std::exception& fallback_error) {
            {std::lock_guard lock(mutex_);requests_.completed(current,samples,fallback_error.what());}
            retire_scenes();active=false;changed();continue;
          }
        }
        retire_scenes();
        work.scene_upload_ms=(monotonic_seconds()-upload_started)*1000;
        if (device_changed) backend_initialization_ms=work.scene_upload_ms;
        if (gpu && (scene_changed || device_changed)) work.gpu_mesh_rebuilds=gpu->rebuilt_meshes();
        if (cpu) {
          if (scene_changed || device_changed) work.gpu_mesh_rebuilds=cpu->rebuilt_meshes(); // backend acceleration rebuilds
          divisor=current.identity ? film_floor(current) : 8;
          if (current.identity) {
            const auto [w,h]=preview_dimensions(current.width,current.height,divisor);
            try {cpu->select_film(current.identity->film,camera,w,h,divisor,current.settings.sampling,current.settings.denoise);}
            catch (const std::exception& error) {
              {std::lock_guard lock(mutex_);requests_.completed(current,samples,error.what());}
              active=false;changed();continue;
            }
            samples=cpu->samples();progress=cpu->sampling_progress();
            cpu_sample_in_progress=films.film(current.identity->film).partial_sample;
          } else reset_cpu();
          set_status(cpu_status(filter_error.empty() ?
              (current.settings.denoise ? "unfiltered · progressive OIDN 2.5.1" : "unfiltered · denoising off") : filter_error));
        }
        // A film restarted by the backend (e.g. Denoise toggled) has no filtered image.
        if (!samples) refined=false;
        first_image=samples>0;
        sample_started=monotonic_seconds();cpu_batch_peak=0;
      }
      if (!active) continue;
      const bool idle=monotonic_seconds()-current.input_seconds>=InteractionQuality::idle_seconds;
      // The canvas's Preview Resolution: the finest divisor a keyed film traces at.
      const unsigned finest=film_floor(current);
      // Sampling is complete at full (or the preview's) resolution once the ceiling is reached or no pixel
      // is still adaptive. Exhaustion never traces further samples; all that may remain
      // is one final filtered handoff of exactly those samples (even a single one).
      const auto exhausted=[&] {
        return divisor==finest && samples && (samples>=current.settings.sample_ceiling || !progress.active_pixels);
      };
      // A queued first image outranks filtering; another retained film's
      // refinement does not permanently prevent every layer from denoising.
      const auto urgent=[&] {
        return requests_.pending && (!requests_.pending->identity ||
            films.film(requests_.pending->identity->film).samples==0);
      };
      const auto can_filter=[&](bool final) {
        if (!current.settings.denoise) return false;
        const auto [w,h]=preview_dimensions(current.width,current.height,divisor);
        if (!filter_error.empty() || (!final && !cadence.due(monotonic_seconds(),idle,std::size_t(w)*h) &&
            !(idle && (samples>=current.settings.sample_ceiling || (samples && !progress.active_pixels))))) return false;
        std::lock_guard lock(mutex_);return !stopping_ && !urgent();
      };
      // Displacement (SG-007): a dicing planned for the settled view can finish after its film
      // stopped sampling; it replaces the traced one and the film restarts.
      try {
        if (exhausted() && (cpu ? !cpu_sample_in_progress && cpu->refresh_displacement() :
                                  gpu && gpu->refresh_displacement(camera))) {
          samples=0;refined=false;cadence.reset();
          if (cpu) reset_cpu();
          sample_started=monotonic_seconds();
        }
      } catch (const std::exception& error) {
        {std::lock_guard lock(mutex_);requests_.completed(current,samples,error.what());}
        active=false;changed();continue;
      }
      const bool done=exhausted();
      // The CPU, and NVIDIA when the filter does not fit the budget, publish the first raw
      // image promptly and filter those very samples on the next handoff.
      const bool filter_existing=first_image && (done || !refined) && samples && (!cpu || !cpu_sample_in_progress) &&
          can_filter(done);
      bool denoise=false;
      double denoise_ms=0,batch_ms=0;
      if (cpu) {
        if (!filter_existing && !done && samples && divisor>finest && idle) {
          divisor/=2;samples=0;refined=false;cadence.reset();
          reset_cpu();
          sample_started=monotonic_seconds();
        }
        if (!filter_existing && !done) {
          bool complete{};
          try {
            // Displacement (SG-007): a dicing planned for the settled view replaces the traced one
            // at a sample boundary; the film restarts with it.
            if (samples && !cpu_sample_in_progress && cpu->refresh_displacement()) {
              samples=0;refined=false;cadence.reset();
              reset_cpu();
              sample_started=monotonic_seconds();
            }
            show_displacement_note();
            cpu_sample_in_progress=true;
            complete=cpu->batch();
          }
          catch (const std::exception& error) {
            {std::lock_guard lock(mutex_);requests_.completed(current,samples,error.what());}
            active=false;changed();continue;
          }
          cpu_batch_peak=std::max(cpu_batch_peak,cpu->batch_ms());
          if (!complete) continue;
          cpu_sample_in_progress=false;
          samples=cpu->samples();batch_ms=cpu_batch_peak;
          progress=cpu->sampling_progress();
        }
        denoise=first_image && can_filter(exhausted());
        if (denoise) {
          set_status(cpu_status("OIDN 2.5.1 filtering…"));
          const auto started=monotonic_seconds();
          try {
            const auto filtered=cpu->denoise([this,idle,started,&urgent](double) {
              std::lock_guard lock(mutex_);
              return !stopping_ && !urgent() &&
                  (idle || (monotonic_seconds()-started)*1000<InteractionQuality::batch_budget_ms);
            });
            const auto [w,h]=preview_dimensions(current.width,current.height,divisor);
            cadence.observe(monotonic_seconds(),(monotonic_seconds()-started)*1000,std::size_t(w)*h);
            if (!filtered) {
              // Never publish partial/cancelled OIDN output. The newest edit owns
              // the next admission; retain timing separately from filtering cost.
              {
                std::lock_guard lock(mutex_);++cpu_cancellations;
                if (requests_.pending) cpu_last_cancel_ms=(monotonic_seconds()-requests_.pending->input_seconds)*1000;
              }
              set_status(cpu_status("unfiltered · OIDN yielded to interaction"));
              continue;
            }
            denoise_ms=*filtered;refined=true;
            set_status(cpu_status("OIDN 2.5.1 denoised"));
          } catch (const std::exception& e) {
            filter_error=std::string("unfiltered · denoising failed: ")+e.what();
            set_status(cpu_status(filter_error));denoise=false;
          }
        } else if (refined && !exhausted()) continue; // Keep sampling; never publish raw samples over a filtered frame.
      } else {
        try {
          if (!filter_existing && !done) {
            // NVIDIA traces at divisors 1/2/4. A 3D Layer's unmeasured first sample starts at 4, later
            // ones fit its measured budget, and its film never turns coarser (that discards samples).
            unsigned desired_divisor=1;
            if (current.identity) {
              auto& cost=layer_cost().trace;
              if (!first_image) desired_divisor=cost.measured() ? cost.divisor() : 4u;
              else if (!idle) desired_divisor=std::min(divisor,cost.divisor());
              desired_divisor=std::max(desired_divisor,finest);
            } else desired_divisor=!first_image ? 4u : idle ? 1u : quality.divisor();
            if (desired_divisor!=divisor) {samples=0;refined=false;cadence.reset();}
            // Idle refinement may trace several samples per batch while few pixels are
            // active, within the batch budget at the last measured cost per sample. Input
            // and the first samples keep single-sample batches for prompt images.
            // Displacement (SG-007): a dicing planned for the settled view replaces the traced
            // one; the film restarts with it (batch dices a restarted film itself).
            if (samples && gpu->refresh_displacement(camera)) {samples=0;refined=false;cadence.reset();}
            show_displacement_note();
            unsigned limit=1;
            if (idle && samples && sample_ms>0)
              limit=std::clamp(unsigned(InteractionQuality::batch_budget_ms/sample_ms),1u,
                  std::min(kMaxBatchSamples,samples<current.settings.sample_ceiling ?
                      current.settings.sample_ceiling-samples : 1u));
            // A failed batch keeps the divisor the film last traced at.
            const auto traced=gpu->batch(camera,samples,desired_divisor,current.settings.sampling,limit);
            samples+=traced;
            divisor=desired_divisor;
            progress=gpu->sampling_progress();
            batch_ms=gpu->batch_ms();sample_ms=batch_ms/traced;
            (current.identity ? layer_cost().trace : quality).observe(sample_ms,divisor);
          }
          // The first sample is filtered before its handoff when the layer's measured filter cost
          // fits the batch budget: a second handoff of the same samples costs far more.
          denoise=can_filter(exhausted());
          if (denoise) {
            denoise_ms=gpu->denoise();refined=true;
            const auto [w,h]=preview_dimensions(current.width,current.height,divisor);
            cadence.observe(monotonic_seconds(),denoise_ms,std::size_t(w)*h);
            if (current.identity) layer_cost().filter=cadence;
          } else if (refined && !exhausted()) continue; // Keep sampling; never publish raw samples over a filtered frame.
        } catch (const RenderBudgetExceeded& error) {
          {std::lock_guard lock(mutex_);requests_.completed(current,samples,error.what());}
          active=false;changed();continue;
        } catch (const std::exception& e) {start_cpu(e.what());continue;}
      }
      // Exhausted with nothing new (the final filter waits for a newer request or failed):
      // nothing to publish, and no further samples.
      // A re-admitted retained film still owes its caller a completion. Final
      // quality/body reconstruction can request the same identity after the old
      // handoff was consumed; skipping it leaves that request Queued forever.
      // Publish the existing samples once, without restarting accumulation.
      if (done && !denoise && !prefix_changed && !admitted) { active=false; continue; }
      prefix_changed=false;
      {
        std::lock_guard lock(mutex_);
        if (stopping_) return;
        if (!requests_.accepts(current)) {active=false;continue;}
        const bool first=!first_image;
        first_image=true;
        const bool same_film=requests_.pending && (!current.identity || !requests_.pending->identity ||
            current.identity->film==requests_.pending->identity->film);
        if (same_film && ((denoise && !first) || requests_.pending->device!=current.device ||
            requests_.pending->width!=current.width || requests_.pending->height!=current.height)) continue;
      }
      auto& stats=work;
      stats.generation=current.generation;stats.samples=samples;stats.batch_ms=batch_ms;
      stats.sampling=progress;
      stats.allocated_bytes=budget_->bytes();
      stats.gpu_buffer_allocations=gpu ? gpu->allocation_count() : 0;
      stats.gpu_texture_uploads=gpu ? gpu->uploaded_textures() : 0;
      stats.backend_initialization_ms=backend_initialization_ms;
      stats.device=cpu ? "CPU / Embree" : "NVIDIA / "+gpu->device_name();
      stats.denoised=denoise;stats.denoise_ms=denoise_ms;
      const auto [w,h]=preview_dimensions(current.width,current.height,divisor);
      stats.width=w;stats.height=h;stats.resolution_divisor=divisor;
      stats.film_width=current.width;stats.film_height=current.height;
      stats.requested_device=current.device;stats.active_device=cpu ? PreviewDevice::cpu : PreviewDevice::nvidia;
      stats.fallback_reason=fallback;stats.cpu_threads=cpu ? cpu->threads() : 0;
      stats.cpu_denoise_cancellations=cpu_cancellations;stats.cpu_last_cancel_ms=cpu_last_cancel_ms;
      stats.input_seconds=current.input_seconds;stats.admitted_seconds=admitted_seconds;
      stats.completed_seconds=monotonic_seconds();stats.sample_ms=(stats.completed_seconds-sample_started)*1000;
      stats.input_to_admission_ms=(admitted_seconds-current.input_seconds)*1000;
      // Keep the worker for the final filtered handoff of exhausted samples (a raw or
      // partially filtered frame is on screen); never for further samples.
      active=!exhausted() || (!denoise && current.settings.denoise && filter_error.empty());
      sample_started=monotonic_seconds();cpu_batch_peak=0;
      if (cpu) {
        // ready_ is false here (the worker waited for the handoff), so the buffer moves.
        const auto view=cpu->display();
        auto reservation=budget_->reserve(RenderAllocation::staging,view.size()*sizeof(DisplayPixel));
        cpu_pixels.assign(view.begin(),view.end());
        {
          std::lock_guard lock(mutex_);
          requests_.completed(current,samples);
          PresentedFrame frame;frame.stats=stats;frame.completion=current.completion;
          frame.reservation=std::move(reservation);frame.host.swap(cpu_pixels);completed_.push_back(std::move(frame));ready_=completed_.size()>=8;
        }
        changed();
        continue;
      }
      try {
        {std::lock_guard lock(mutex_);requests_.completed(current,samples);}
        gpu->publish();
        published=true;published_stats=stats;
        published_completion=current.completion;
        present_gpu();
      } catch (const std::exception& e) {start_cpu(std::string("NVIDIA publication failed: ")+e.what());}
    }
  } catch (const std::exception& e) {
    {std::lock_guard lock(mutex_);error_=e.what();status_="Path tracer stopped: "+error_;}
    changed();
  }
  drop_gpu();
}
}
