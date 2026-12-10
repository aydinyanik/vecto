#include "vecto/platform/environment.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "product_canvas_path_tracer.hpp"
#ifdef VECTO_GLTF_CANVAS
#include "product_canvas_filament.hpp"
#endif
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>

#ifdef VECTO_HAS_SOLID_RENDER
#include "path_tracer_artwork.hpp"
#include "path_tracer_layer_state.hpp"
#include "path_tracer_worker.hpp"
#include "solid/render/preview_memory.hpp"
#include "solid/render/canvas_film.hpp"
#include "solid/render/interaction_quality.hpp"
#include "solid/render/instance_batch_scene.hpp"
#include "solid/render/scheduler.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "../../renderer/linux/solid_vulkan_interop.hpp"
#include "../../renderer/linux/linux_vulkan_context.hpp"
#include "../../renderer/linux/linux_vulkan_devices.hpp"
#include "../../renderer/skia_traced_layer.hpp"
#include "../../renderer/skia_layer_3d_body.hpp"
#include "../../renderer/skia_layer_3d_sources.hpp"
#include "../../renderer/skia_working_color.hpp"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/spatial_scene.hpp"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QMetaObject>
#include <QTimer>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <unordered_map>
#endif

namespace vecto::ui::windows {
#ifdef VECTO_HAS_SOLID_RENDER
namespace {
std::string gigabytes(std::size_t bytes) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.1f GB", double(bytes) / 1e9);
  return text;
}
std::string memory_full_message(const solid::PreviewAdmission& admission) {
  return "3D rendering stopped: this view needs " + gigabytes(admission.required) + " of GPU memory and " +
      gigabytes(admission.available) + " is available. Zoom out or make the 3D Layer smaller on screen to resume.";
}
}
struct PathTracerController::Impl final {
  renderer::NativeCompositionPresenter& presenter;
  std::function<void(bool)> refresh;
  std::function<void(const std::string&)> report;
  std::function<void(const std::string&)> memory_full;
  #ifdef VECTO_GLTF_CANVAS
  std::unique_ptr<FilamentLayerController> filament;
  bool filament_presented{};
#endif
  bool enabled{}, failed{}, interop{}, host_artwork{}, force_submit{}, memory_warned{};
  Preview preview;
  // Object particle exports (particles-3d.md 8.7): one is still in work, so the next refresh
  // submits again although the scene is unchanged; and a timer is queued for that refresh.
  bool objects_pending{}, objects_poll{};
  const bool latency_trace{vecto::platform::environment_set("VECTO_SOLID_LATENCY_TRACE")};
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  std::shared_ptr<std::atomic_bool> queued = std::make_shared<std::atomic_bool>(false);
  std::shared_ptr<std::atomic_bool> host_queued = std::make_shared<std::atomic_bool>(false);
  // Refinement samples redraw the canvas at most once per display refresh.
  std::shared_ptr<std::atomic_bool> paced = std::make_shared<std::atomic_bool>(false);
  double last_rebuild_seconds{};
  static constexpr double kFirstImageWaitSeconds = 0.5;
  std::unique_ptr<solid::Scheduler> scheduler;
  std::shared_ptr<renderer::TracedLayer> layer = std::make_shared<renderer::TracedLayer>();
  std::optional<std::array<unsigned char, 16>> vulkan_uuid;
  std::uint64_t ring_serial{}, session{1}, retirement_serial{}, presentation_serial{};
  unsigned ring_width{}, ring_height{};
  bool ring_failed{};
  std::string ring_error, message, reported;
  core::Uuid document;
  PathTracerArtwork artwork{[this, token = std::weak_ptr<bool>(alive), flag = host_queued] {
    if (flag->exchange(true)) return;
    QMetaObject::invokeMethod(QCoreApplication::instance(), [this, token, flag] {
      flag->store(false);
      if (const auto guard = token.lock(); guard && *guard && enabled) {
        force_submit = true; if (refresh) refresh(true);
      }
    }, Qt::QueuedConnection);
  }};
  std::unordered_map<core::Layer3DKey, PathTracerLayerState, core::Layer3DKeyHash> entries;
  PathTracerRepresentation representation;
  std::unordered_set<core::SolidFrameOccurrence, core::SolidFrameOccurrenceHash> unseen_membership;
  core::SolidSourceCache sources;
  const core::EvaluatedScene* source{};
  std::uint64_t source_generation{}, sampled_revision{};
  std::shared_ptr<const std::uint8_t> source_identity;
  std::optional<core::EvaluatedScene> presented;
  std::vector<bool> keep;

  Impl(renderer::NativeCompositionPresenter& p, std::function<void(bool)> r, std::function<void(const std::string&)> e,
       std::function<void(const std::string&)> m)
      : presenter(p), refresh(std::move(r)), report(std::move(e)), memory_full(std::move(m)) {}
  ~Impl() {
    *alive = false;
    if (scheduler) {
      scheduler->stop();
      solid::PresentedFrame frame; std::vector<solid::RingSlot> lost;
      while (scheduler->take(frame, lost) == solid::Scheduler::Take::frame) {
        if (frame.written) layer->written(frame.written->ring, frame.written->slot, 0, 0, {}, 0, false);
        for (const auto& slot : lost) layer->lost(slot.ring, slot.slot);
      }
      for (const auto& slot : lost) layer->lost(slot.ring, slot.slot);
      scheduler.reset();
    }
    presenter.set_traced_layer(nullptr);
  }
  void ensure_scheduler() {
    if (scheduler) return;
    auto worker=make_path_tracer_worker();
    vulkan_uuid=worker.device_uuid;
    interop=worker.interop;
    scheduler=std::move(worker.scheduler);
    scheduler->set_ready_callback([this,alive=std::weak_ptr<bool>(alive),queued=queued] {
      if (queued->exchange(true)) return; // One queued hand-over at a time.
      QMetaObject::invokeMethod(QCoreApplication::instance(),[this,alive,queued] {
        queued->store(false);
        if (const auto token=alive.lock(); token && *token) on_ready();
      },Qt::QueuedConnection);
    });
    layer->set_released_callback([this] { offer_slots(); });
#ifndef VECTO_GLTF_CANVAS
    presenter.set_traced_layer(layer);
#endif
  }
  void offer_slots() {
    if (!scheduler) return;
    const auto ring=layer->ring_id();
    for (const auto slot:layer->take_offers()) scheduler->offer(ring,slot);
  }
  // The ring matches the admitted preview raster. A new ring replaces the old one in the worker first:
  // slots it never took come back at once, the others when the worker returns them.
  void ensure_ring(unsigned width,unsigned height) {
    if (!interop) return;
    // The ring only has to hold the largest frame. A 3D Layer's crop changes size on
    // almost every orbit or drag step; replacing the ring each time reallocated and
    // re-imported its images and semaphores while frames were in flight. It grows with
    // headroom and shrinks only once it is four times larger than needed.
    const bool fits=width<=ring_width && height<=ring_height;
    const bool oversized=std::size_t(width)*height*4<std::size_t(ring_width)*ring_height;
    if ((layer->ring() || ring_failed) && fits && !oversized) return;
    const auto padded=[](unsigned extent) {return (extent+extent/8+63)/64*64;};
    ring_width=padded(width); ring_height=padded(height);
    std::string error;
    auto made=make_path_tracer_ring(ring_width,ring_height,++ring_serial,*vulkan_uuid,scheduler->budget(),error);
    if (!made) {
      ring_failed=true; ring_error="GPU interop unavailable: "+error;
      for (const auto slot:scheduler->set_ring(nullptr)) layer->revoked(layer->ring_id(),slot);
      return;
    }
    ring_failed=false; ring_error.clear();
    const auto previous=layer->ring_id();
    layer->set_ring(std::move(made->ring),made->exported->id);
    for (const auto slot:scheduler->set_ring(std::move(made->exported))) layer->revoked(previous,slot);
    offer_slots();
  }

  void set_message(std::string text, bool error) {
    message = std::move(text); failed = error;
    if (error && reported != message) { reported = message; if (report) report(message); }
  }
  void retire(const core::Layer3DKey& key) {
    const auto token = ++retirement_serial;
    if (scheduler) scheduler->retire({session, key}, token);
    layer->retire_body({session, key}, token);
    entries.erase(key); presented.reset();
  }
  void clear() {
    std::vector<core::Layer3DKey> keys;
    for (const auto& [key, state] : entries) { (void)state; keys.push_back(key); }
    for (const auto& key : keys) retire(key);
    representation.clear(); unseen_membership.clear(); artwork.clear(); layer->hide(); presented.reset(); source = nullptr;
  }
  bool authoritative(const core::Document& sampled, const PathTracerLayerState& state) const {
    const auto& key = state.scope.key;
    if (!sampled.layers_3d.find(key.owner)) return false;
    const auto root = key.occurrence.expansion_path.empty() ? key.owner : key.occurrence.expansion_path.front().owner;
    if (!active_participant(sampled, root, key.artboard)) return false;
    for (const auto& participant : state.scope.participants) {
      const auto& id = participant.id;
      if ((id.kind == core::Layer3DParticipantKind::solid && !sampled.solids.solid(id.intent_owner)) ||
          (id.kind == core::Layer3DParticipantKind::catcher && !sampled.planes.plane(id.intent_owner)) ||
          (id.kind == core::Layer3DParticipantKind::area_light && !sampled.area_lights.area_light(id.intent_owner))) return false;
      for (const auto& edge : id.occurrence.expansion_path)
        if (edge.kind == core::OccurrenceExpansionKind::instance_reference) {
          const auto* instance = sampled.find_instance(edge.owner);
          if (!instance || instance->source != edge.source_root) return false;
        }
    }
    return true;
  }
  bool live_unseen_solid(const core::Document& sampled, const core::SolidFrameOccurrence& occurrence) const {
    if (!sampled.solids.solid(occurrence.solid_owner)) return false;
    const auto* board = sampled.owning_artboard(occurrence.owner);
    if (!board || !active_participant(sampled, occurrence.owner, board->id)) return false;
    auto source = occurrence.source.empty() ? occurrence.owner : occurrence.source;
    for (auto edge = occurrence.expansion_path.rbegin(); edge != occurrence.expansion_path.rend(); ++edge) {
      if (edge->kind == core::OccurrenceExpansionKind::instance_reference) {
        const auto* instance = sampled.find_instance(edge->owner);
        if (!instance || instance->source != edge->source_root) return false;
      }
      bool reached{};
      for (auto node = std::optional{source}; node; node = sampled.parent_of(*node)) {
        if (!sampled.contains_node(*node) || sampled.visibility_of(*node) == core::Visibility::off ||
            sampled.enabled_of(*node) == false) return false;
        if (*node == edge->source_root) { reached = true; break; }
      }
      if (!reached) return false;
      source = edge->owner;
    }
    return true;
  }
  void reconcile(const core::EvaluatedScene& scene, const core::Document& sampled) {
    if (document != sampled.id()) { clear(); ++session; document = sampled.id(); }
    std::unordered_set<core::Layer3DKey, core::Layer3DKeyHash> published;
    std::vector<core::SolidFrameOccurrence> membership;
    if (scene.layers_3d) for (const auto& scope : scene.layers_3d->layers) {
      published.insert(scope.key);
      for (const auto& participant : scope.participants)
        if (participant.id.kind == core::Layer3DParticipantKind::solid) membership.push_back(participant.id.occurrence);
    }
    std::unordered_set<core::Uuid> evaluated_boards;
    for (const auto& board : scene.artboards) evaluated_boards.insert(board.id);
    // Retain lifetime identity when a moved destination is temporarily absent
    // from evaluation, even after the old aggregate has been retired.
    for (const auto& [key, state] : entries) {
      (void)key;
      for (const auto& participant : state.scope.participants) if (participant.id.kind == core::Layer3DParticipantKind::solid) {
        const auto& occurrence = participant.id.occurrence;
        const auto* board = sampled.owning_artboard(occurrence.owner);
        if (board && !evaluated_boards.contains(board->id) && live_unseen_solid(sampled, occurrence))
          unseen_membership.insert(occurrence);
      }
    }
    std::erase_if(unseen_membership, [&](const auto& occurrence) {
      const auto* board = sampled.owning_artboard(occurrence.owner);
      return !board || evaluated_boards.contains(board->id) || !live_unseen_solid(sampled, occurrence);
    });
    membership.insert(membership.end(), unseen_membership.begin(), unseen_membership.end());
    std::vector<core::Layer3DKey> removed;
    for (auto& [key, state] : entries) {
      if (published.contains(key)) continue;
      const bool evaluated = evaluated_boards.contains(key.artboard);
      if (evaluated || !authoritative(sampled, state)) removed.push_back(key);
      else {
        state.suspended = true;
        if (scheduler) scheduler->suspend({session, key});
        for (const auto& participant : state.scope.participants)
          if (participant.id.kind == core::Layer3DParticipantKind::solid) membership.push_back(participant.id.occurrence);
      }
    }
    // Reconcile the whole publication before retiring source aggregates: moved
    // occurrences retain representation, while their destination starts its own film.
    if (representation.retire_membership(membership)) presented.reset();
    for (const auto& key : removed) retire(key);
  }
  void submit(const core::EvaluatedScene& scene, const core::Document& sampled, std::span<const ArtboardView> views) {
    objects_pending = false;
    reconcile(scene, sampled);
    if (!scene.layers_3d) return;
    ensure_scheduler();
    layer->set_memory_admission([budget=scheduler->budget()](std::size_t bytes) {
      return budget->reserve(solid::RenderAllocation::bodies,bytes);
    });
    const auto gathers = solid::gather_layers_3d(scene, sampled, {}, &sources);
    const auto source_index = renderer::index_layer_3d_sources(scene,scheduler->budget());
    std::unordered_map<core::Layer3DKey,solid::CanvasFilm,core::Layer3DKeyHash> crops;
    std::vector<solid::PreviewRaster> rasters;
    std::size_t preview_pixels{};
    for (const auto& scope:scene.layers_3d->layers) {
      const auto board=std::ranges::find(views,scope.key.artboard,&ArtboardView::artboard);
      if (board==views.end() || !board->view || !board->view->physical_width || !board->view->physical_height) continue;
      const auto& view=*board->view;
      const auto inverse=core::inverse(view.board_to_world);
      if (!inverse) continue;
      const auto world_at=[&](double x,double y) {
        return view.projection.view_to_world({x/view.projection.device_scale,y/view.projection.device_scale});
      };
      const auto first=world_at(0,0),last=world_at(view.physical_width,view.physical_height);
      const auto origin=core::transform_point(*inverse,first);
      const auto across=core::transform_point(*inverse,world_at(view.physical_width,0));
      const auto down=core::transform_point(*inverse,world_at(0,view.physical_height));
      const auto crop=solid::crop_canvas_film(
          solid::canvas_layer_bounds(scene,scope,gathers,view.camera,view.board_to_world),
          {first.x,first.y,last.x-first.x,last.y-first.y},
          {across.x-origin.x,down.x-origin.x,origin.x,across.y-origin.y,down.y-origin.y,origin.y},
          view.physical_width,view.physical_height);
      crops.emplace(scope.key,crop);
      if (crop.width && crop.height) {
        rasters.push_back({crop.width,crop.height,scope.regions.size(),layer_body_reservation(scope,1,1),
            gathers.at(scope.key).settings.denoise});
        preview_pixels+=std::size_t(crop.width)*crop.height*std::max(std::size_t(1),scope.regions.size());
      }
    }
    // Never lower resolution for memory: films that do not fit stop rendering.
    const auto admission=solid::preview_memory_admission(*scheduler->budget(),rasters);
    const bool fits=admission.fits;
    unsigned ring_w{},ring_h{};
    for (const auto& raster:rasters) {ring_w=std::max(ring_w,raster.width);ring_h=std::max(ring_h,raster.height);}
    if (fits && ring_w && ring_h) ensure_ring(ring_w,ring_h);
    bool memory_stopped{};
    for (const auto& scope : scene.layers_3d->layers) {
      if (const auto existing = entries.find(scope.key); existing != entries.end() &&
          std::ranges::any_of(existing->second.scope.participants, [&](const auto& old) {
            return std::ranges::find(scope.participants, old.id, &core::Layer3DParticipant::id) == scope.participants.end();
          })) retire(scope.key);
      auto [entry, inserted] = entries.try_emplace(scope.key);
      auto& state = entry->second;
      if (inserted) state.retirement = ++retirement_serial;
      const auto board = std::ranges::find(views, scope.key.artboard, &ArtboardView::artboard);
      if (board == views.end() || !board->view || !board->view->physical_width || !board->view->physical_height) {
        if (!state.submitted) state.scope = scope;
        state.suspended = true;
        scheduler->suspend({session, scope.key});
        state.error = board == views.end() ? "Artboard evaluation unavailable" : board->error;
        continue;
      }
      const auto& view = *board->view;
      const auto crop=crops.find(scope.key);
      if (crop==crops.end() || !crop->second.width || !crop->second.height) {
        stop_layer(state);state.scope=scope;
        continue;
      }
      // A failed allocation retries once the view, the transport or the total
      // canvas extent changes.
      if (!state.view || !same_view(*state.view,view) || !same_layer_transport(state.scope.revisions,scope.revisions) ||
          preview_pixels<state.preview_pixels)
        state.memory_stopped=false;
      state.preview_pixels=preview_pixels;
      if (state.memory_stopped) {memory_stopped=true;continue;}
      if (!fits) {
        stop_layer(state);state.scope=scope;state.error=memory_full_message(admission);memory_stopped=true;
        continue;
      }
      const auto width=crop->second.width,height=crop->second.height;
      state.body_reservation_bytes=layer_body_reservation(scope,width,height);
      const auto& gather = gathers.at(scope.key);
      auto input = solid::gathered_input(gather);
      // The cogwheel's Preview Samples and Preview Resolution limit only this canvas's trace.
      if (preview.sample_limit)
        input.settings.sample_ceiling = std::min(input.settings.sample_ceiling, preview.sample_limit);
      input.settings.minimum_divisor = preview.resolution_divisor;
      input.artwork = artwork.planes(scene, gather, view.camera, interop ? vulkan_uuid : std::nullopt, host_artwork || !interop, source_index);
      if (!artwork.ready()) { state.error = artwork.error(); continue; }
      input.material_artwork=artwork.material_textures(scene,gather,view.camera,interop ? vulkan_uuid : std::nullopt,host_artwork || !interop,source_index);
      if(!artwork.ready()){state.error=artwork.error();continue;}
      input.primary_program = std::make_shared<const solid::PrimaryCompositionProgram>(solid::compile_primary_composition(scope, gather));
      input.camera = view.camera;
      input.film = crop->second.mapping;
      input.width = width; input.height = height; input.device_uuid = vulkan_uuid;
      if (const auto* authored_board = sampled.find_artboard(scope.key.artboard)) {
        input.artboard_width = authored_board->width; input.artboard_height = authored_board->height;
      }
      input.instance_batches = particle_objects(state, scope, gather, view.camera, input.rendering_space);
      // Nothing to trace at this frame, as Object particles without live copies (the first frame
      // after a rewind): the tracer refuses an empty scene, and the layer kept its previous traced
      // image. Show the untraced content until there is something to trace again.
      if (input.objects.empty() && input.catchers.empty() && input.lights.empty() && input.artwork.empty() &&
          !solid::has_batch_instances(input)) {
        stop_layer(state);
        state.scope = scope;
        continue;
      }
      const bool transport_changed = !state.submitted || state.input.material_artwork!=input.material_artwork || !same_layer_transport(state.scope.revisions, scope.revisions) ||
          state.input.environment_source != input.environment_source || state.input.rendering_space != input.rendering_space ||
          state.input.instance_batches != input.instance_batches;
      const bool film_changed = !state.view || !same_view(*state.view, view) ||
          state.input.width!=width || state.input.height!=height || state.input.film!=input.film ||
          state.input.settings.minimum_divisor!=input.settings.minimum_divisor;
      const bool body_changed = !state.submitted || state.scope.revisions.composition != scope.revisions.composition ||
          state.scope.revisions.body_appearance != scope.revisions.body_appearance;
      const bool policy_changed = !state.submitted || state.scope.revisions.sampling != scope.revisions.sampling ||
          state.input.settings.sample_ceiling != input.settings.sample_ceiling;
      const bool resume = state.suspended;
      // One pose in flight per layer: while the submitted pose has not shown its first
      // image, a newer edit waits for it, then submits the newest pose. Superseding it
      // instead discards every sample once edits outpace a trace, and the layer would
      // keep its pre-drag image until the input stops.
      if ((transport_changed || film_changed || body_changed || policy_changed) && !resume && !force_submit &&
          state.awaiting_first_image && solid::monotonic_seconds() - state.submitted_seconds < kFirstImageWaitSeconds) {
        defer_submission(state);
        continue;
      }
      if (transport_changed) ++state.generation;
      if (film_changed) ++state.film_epoch;
      state.view = view; state.scope = scope; state.suspended = false; state.error.clear();
      if (transport_changed || film_changed) state.regions.clear();
      else std::erase_if(state.regions, [&](const auto& region) {
        return std::ranges::find(scope.regions, region.first, &core::Layer3DRegion::key) == scope.regions.end();
      });
      scheduler->suspend({session, scope.key}, false);
      if (!transport_changed && !film_changed && !body_changed && !policy_changed && !resume && !force_submit) continue;
      state.world = crop->second.world;
      input.generation = state.generation; input.input_seconds = solid::monotonic_seconds();
      solid::SolidFrameCompletion completion;
      completion.generation = state.generation; completion.retirement = state.retirement; completion.session = session;
      completion.layer = scope.key; completion.world = state.world;
      completion.program_revision = scope.revisions.composition; completion.artwork_revision = scope.revisions.artwork;
      for (const auto& participant : scope.participants) {
        completion.participants.push_back(participant.id);
        if (participant.id.kind == core::Layer3DParticipantKind::solid) completion.occurrences.push_back(participant.id.occurrence);
      }
      input.completion = std::make_shared<const solid::SolidFrameCompletion>(std::move(completion));
      input.identity = solid::LayerRenderIdentity{{{{session, scope.key}, state.generation, state.retirement}, {}, state.film_epoch},
          input.film, {scope.revisions.composition, scope.revisions.artwork, 0, {}}};
      solid::bind_frame_identity(input);
      state.input = input;
      state.sources = std::make_shared<const renderer::Layer3DSourceSet>(renderer::prepare_layer_3d_sources(source_index, scope));
      state.submitted = true; state.dirty = true; state.builder.reset();
      state.awaiting_first_image = true; state.deferred = false; state.submitted_seconds = solid::monotonic_seconds();
      scheduler->submit_layer(std::move(input));
    }
    force_submit = false;
    if (memory_stopped) warn_memory(fits ? "3D rendering stopped: GPU memory ran out." : memory_full_message(admission));
    else memory_warned=false;
    rebuild_ready();
  }
  // The Object particles of the layer's 3D Particle Systems as traced instances (particles-3d.md
  // 8.7). Their export from the GPU simulation never blocks: while one is in work the layer keeps
  // the instances it has and this asks again shortly.
  std::vector<std::shared_ptr<const solid::SolidInstanceBatch>> particle_objects(PathTracerLayerState& state,
      const core::Layer3DScope& scope, const solid::SolidGather& gather, const core::CameraView& camera,
      core::RenderingSpace space) {
    state.object_note.clear();
    if (gather.particle_systems.empty()) return {};
    std::vector<renderer::ParticleObjectRequest> requests;
    for (const auto& [owner, participant] : gather.particle_systems)
      for (const auto& command : scope.body_program)
        if (command.operation == core::Layer3DPaintOperation::draw_particles && command.particles &&
            command.particles->owner == owner) {
          // The frame the layer's body draws: the body then finds its simulation done.
          requests.push_back({renderer::body_particle_frame(*state.caches, command.particles, camera, true), participant});
          break;
        }
    std::string error;
    const auto context = renderer::linux_platform::shared_canvas_context(error);
    if (!context) {
      state.object_note = "Object particles need the GPU canvas: " + error;
      return {};
    }
    auto exported = state.object_exports->batches(*state.caches, context->context.get(), requests, space, false, false);
    state.object_note = std::move(exported.diagnostic);
    if (exported.pending) {
      objects_pending = true;
      poll_particle_objects();
    }
    return std::move(exported.batches);
  }
  void poll_particle_objects() {
    if (objects_poll) return;
    objects_poll = true;
    QTimer::singleShot(std::chrono::milliseconds(4), Qt::PreciseTimer, QCoreApplication::instance(),
        [this, token = std::weak_ptr<bool>(alive)] {
          const auto guard = token.lock();
          if (!guard || !*guard) return;
          objects_poll = false;
          if (enabled && refresh) refresh(true);
        });
  }
  std::vector<renderer::PreparedLayer3DBody> children(const PathTracerLayerState& state) const {
    std::vector<renderer::PreparedLayer3DBody> result;
    for (const auto& [key, child] : entries) {
      (void)key;
      if (child.scope.parent_layer != state.scope.key) continue;
      if (!child.ready || child.dirty || child.builder) return {};
      result.push_back(*child.ready);
    }
    return result;
  }
  void begin_body(PathTracerLayerState& state) {
    if (!state.dirty || state.suspended || !state.sources) return;
    const auto child_bodies = children(state);
    const auto child_count = std::ranges::count_if(entries, [&](const auto& entry) { return entry.second.scope.parent_layer == state.scope.key; });
    if (child_bodies.size() != static_cast<std::size_t>(child_count)) return;
    sk_sp<SkSurface> surface;
    renderer::Layer3DPrefixExport exporter;
    if (interop && !host_artwork) {
      std::string error;
      const auto context = renderer::linux_platform::shared_canvas_context(error);
      if (!context) throw std::runtime_error("3D Layer body context unavailable: " + error);
      surface = SkSurfaces::RenderTarget(context->context.get(), skgpu::Budgeted::kYes,
          renderer::working_info(state.input.width, state.input.height));
      exporter = [device = *vulkan_uuid](const auto& image, auto space) {
        return renderer::export_layer_3d_prefix(image, space, device);
      };
    } else surface = SkSurfaces::Raster(renderer::working_info(state.input.width, state.input.height));
    state.prefix_chain = state.scope.revisions.composition;
    for (const auto& child : child_bodies)
      state.prefix_chain ^= child.presentation_revision + 0x9e3779b9u + (state.prefix_chain << 6) + (state.prefix_chain >> 2);
    state.builder = std::make_unique<renderer::Layer3DBodyBuilder>(state.sources, state.scope, state.input.primary_program,
        std::move(surface), state.world, state.generation, state.retirement, session, std::move(exporter),
        state.input.film, child_bodies, state.film_epoch, scheduler->budget(),
        renderer::Layer3DRegionMode::traced_replacement,state.input.camera,false,state.caches);
    state.builder->particle_solids(state.input.objects);
    advance_body(state);
  }
  void advance_body(PathTracerLayerState& state) {
    while (const auto pending = state.builder->advance()) {
      auto request = *pending;
      request.prefix_revision ^= state.prefix_chain;
      request.dependencies.prefix = request.prefix_revision;
      request.sample_target = state.input.settings.sample_ceiling;
      auto& region = state.regions[request.key];
      const bool same = region.requested && same_region_request(region.request, request);
      if (!same) {
        region.image.reset();region.allocation.reset(); region.samples = 0; region.divisor = 0; region.request = request; region.requested = true;
        if (!scheduler->update_region({session, state.scope.key}, request)) throw std::runtime_error("3D Layer regional request was rejected");
        return;
      }
      if (region.request.sample_target != request.sample_target) {
        region.request.sample_target = request.sample_target;
        if (!scheduler->update_region({session, state.scope.key}, request))
          throw std::runtime_error("3D Layer sampling update was rejected");
      }
      if (!region.image) return;
      solid::PrimaryRegionResult result; result.input = *pending; result.complete = true;
      state.builder->accept_region(std::move(result), region.image);
      state.prefix_chain ^= region.presentation + 0x9e3779b9u + (state.prefix_chain << 6) + (state.prefix_chain >> 2);
    }
    state.ready = state.builder->finish();
    const auto statistics = state.builder->stats();
    if (statistics.readbacks) state.error = "CPU prefix readback " + std::to_string(statistics.readback_bytes) + " bytes";
    state.builder.reset(); state.dirty = false;
    if (state.scope.parent_layer) if (const auto parent = entries.find(*state.scope.parent_layer); parent != entries.end()) {
      parent->second.dirty = true; parent->second.builder.reset();
    }
  }
  bool collect(const core::Layer3DKey& key, std::vector<renderer::PreparedLayer3DBody>& result) const {
    const auto entry = entries.find(key);
    if (entry == entries.end() || !entry->second.ready || entry->second.dirty || entry->second.builder) return false;
    const auto& body = *entry->second.ready;
    for (const auto& dependency : body.dependencies.children) {
      const auto child = entries.find(dependency.scene.layer.layer);
      if (child == entries.end() || !child->second.ready || child->second.ready->presentation_revision != dependency.presentation ||
          !collect(child->first, result)) return false;
    }
    result.push_back(body); return true;
  }
  void rebuild_ready() {
    // Each successful child advances its parent; a bounded topological pass never
    // starts transport itself and stops at the first unresolved regional prefix.
    for (std::size_t pass = 0; pass < entries.size(); ++pass) {
      bool progress{};
      for (auto& [key, state] : entries) {
        (void)key;
        if (!state.dirty || state.builder || state.suspended) continue;
        try { begin_body(state); progress |= !state.dirty; }
        catch (const solid::RenderBudgetExceeded& error) {stop_for_memory(state,error.what());}
        catch (const std::exception& error) { state.error = error.what(); set_message(state.error, true); }
      }
      if (!progress) break;
    }
    auto provider = layer->provider();
    std::vector<renderer::PreparedLayer3DBody> adopted(provider.bodies.begin(), provider.bodies.end());
    bool changed{};
    for (const auto& [key, state] : entries) {
      if (state.scope.parent_layer) continue;
      std::vector<renderer::PreparedLayer3DBody> candidate;
      if (!collect(key, candidate)) continue;
      for (auto& body : candidate) {
        const auto prior = std::ranges::find(adopted, body.key, &renderer::PreparedLayer3DBody::key);
        if (prior != adopted.end() && prior->presentation_revision == body.presentation_revision) continue;
        if (prior == adopted.end()) adopted.push_back(std::move(body)); else *prior = std::move(body);
        changed = true;
      }
    }
    if (!changed) return;
    // Failed adoption leaves both the shown collection and representation untouched.
    layer->adopt_bodies(std::move(adopted));
    for (const auto& body : layer->provider().bodies) (void)representation.adopt(body.represented_solids);
    presented.reset();
    if (refresh) refresh(true);
  }
  void update_message() {
    // A stopped worker cannot drain its last Queued request. Report its terminal
    // error instead of making native_layers_ready() appear to be refining forever.
    if (scheduler) if (const auto error = scheduler->error(); !error.empty()) {
      set_message("Path tracer stopped: " + error, true);
      return;
    }
    std::string text; bool error{};
    for (const auto& [key, state] : entries) {
      const auto status = scheduler ? scheduler->status({session, key}) : std::nullopt;
      if (!text.empty()) text += " · ";
      text += state.suspended ? "Suspended" : status ? status->message : "Preparing 3D Layer";
      if (!state.error.empty()) text += " · " + state.error;
      if (!state.object_note.empty()) text += " · " + state.object_note;
      if (status && !status->error.empty()) { text += " · " + status->error; error = true; }
    }
    if (!ring_error.empty()) text += " · " + ring_error;
    set_message(std::move(text), error);
  }
  // A region's first image (a new pose) is drawn at once. Further samples of the same
  // pose wait for the next display refresh: drawing them faster than the display
  // shows them only delays the next input.
  void rebuild_paced(bool immediate) {
    const auto* screen = QGuiApplication::primaryScreen();
    const double refresh_hz = screen && screen->refreshRate() > 1 ? screen->refreshRate() : 60.0;
    const double wait = last_rebuild_seconds + 1.0 / refresh_hz - solid::monotonic_seconds();
    if (!immediate && wait > 0) {
      if (!paced->exchange(true))
        QTimer::singleShot(std::chrono::microseconds(std::int64_t(std::ceil(wait * 1e6))), Qt::PreciseTimer,
            QCoreApplication::instance(), [this, token = std::weak_ptr<bool>(alive), flag = paced] {
              flag->store(false);
              if (const auto guard = token.lock(); guard && *guard && enabled) rebuild_paced(true);
            });
      return;
    }
    last_rebuild_seconds = solid::monotonic_seconds();
    try { rebuild_ready(); } catch (const std::exception& error) { set_message(error.what(), true); }
  }
  void on_ready() {
    if (!scheduler) return;
    // Adopt every frame waiting here, then rebuild the bodies and redraw the canvas
    // once. A redraw per frame let a backlog of refinement samples hold the UI
    // thread for many canvas frames, so drag steps reached the tracer late.
    bool rebuild{}, first_image{};
    unsigned count{};
    for (; count < 16; ++count) {
      solid::PresentedFrame frame; std::vector<solid::RingSlot> lost;
      const auto taken = scheduler->take(frame, lost);
      for (const auto& slot : lost) layer->lost(slot.ring, slot.slot);
      if (taken != solid::Scheduler::Take::frame) {
        if (taken == solid::Scheduler::Take::busy && !queued->exchange(true))
          QTimer::singleShot(1, QCoreApplication::instance(), [this, token = std::weak_ptr<bool>(alive), flag = queued] {
            flag->store(false); if (const auto guard = token.lock(); guard && *guard && enabled) on_ready();
          });
        break;
      }
      const auto& completion = frame.completion;
      auto found = completion && completion->layer ? entries.find(*completion->layer) : entries.end();
      const bool current = enabled && completion && completion->session == session && found != entries.end() &&
          frame.stats.generation == completion->generation && matches_region_completion(found->second, *completion);
      bool adopted{};
      if (frame.written) {
        std::string error;
        const auto context = current ? renderer::linux_platform::shared_canvas_context(error) : nullptr;
        layer->written(frame.written->ring, frame.written->slot, frame.stats.width, frame.stats.height,
            current ? completion->world : core::Rect{}, frame.stats.generation, current && bool(context));
        adopted = current && context && layer->prepare(*context->context) && layer->generation() == frame.stats.generation;
      } else if (current && !frame.host.empty())
        adopted = layer->upload(reinterpret_cast<const std::uint16_t*>(frame.host.data()), frame.stats.width, frame.stats.height,
            completion->world, frame.stats.generation);
      offer_slots();
      if (!current) continue;
      if (!adopted) { set_message("The path tracer frame could not be adopted", true); continue; }
      // GPU frames may use host delivery while a presentation ring is unavailable
      // or undersized. That transport fallback does not require CPU artwork inputs.
      if ((!interop || frame.stats.active_device == solid::PreviewDevice::cpu) && !host_artwork) {
        host_artwork = true; force_submit = true;
        for (auto& [key, pending] : entries) {
          (void)key; pending.regions.clear(); pending.ready.reset(); pending.builder.reset(); pending.dirty = true;
        }
        if (refresh) refresh(true);
        continue;
      }
      auto& state = found->second;
      auto& region = state.regions.at(completion->identity->film.region);
      // A finer frame replaces a coarse one even though its accumulation restarts.
      const auto divisor = frame.stats.resolution_divisor;
      if (region.divisor && (divisor > region.divisor || (divisor == region.divisor && frame.stats.samples < region.samples))) continue;
      first_image |= !region.image;
      state.awaiting_first_image = false;
      region.image = layer->prepared_image();region.allocation=layer->prepared_allocation(); region.samples = frame.stats.samples;
      region.divisor = divisor; region.presentation = ++presentation_serial;
      if (latency_trace) {
        const auto& s = frame.stats;
        std::fprintf(stderr, "solid-latency t=%.3f layer=%zu gen=%llu spp=%u den=%d px=%ux%u admit=%.1f render=%.1f handoff=%.1f total=%.1f batch=%.1f denoise=%.1f mesh=%.1f upload=%.1f gpu_alloc=%llu cache_bytes=%zu gpu_bytes=%zu texture_uploads=%u\n",
            solid::monotonic_seconds(), core::Layer3DKeyHash{}(*completion->layer) % 100000, static_cast<unsigned long long>(s.generation), s.samples, int(s.denoised),
            s.width, s.height, s.input_to_admission_ms, (s.completed_seconds - s.admitted_seconds) * 1000, s.completion_to_handoff_ms,
            (solid::monotonic_seconds() - s.input_seconds) * 1000, s.batch_ms, s.denoise_ms, s.mesh_build_ms, s.scene_upload_ms,
            static_cast<unsigned long long>(s.gpu_buffer_allocations), s.cached_mesh_bytes, s.allocated_bytes, s.gpu_texture_uploads);
      }
      state.builder.reset(); state.dirty = true;
      rebuild = true;
    }
    if (rebuild) rebuild_paced(first_image);
    if (count == 16 && !queued->exchange(true))
      QMetaObject::invokeMethod(QCoreApplication::instance(), [this, token = std::weak_ptr<bool>(alive), flag = queued] {
        flag->store(false); if (const auto guard = token.lock(); guard && *guard && enabled) on_ready();
      }, Qt::QueuedConnection);
    for (auto& [key,state]:entries) {
      const auto status=scheduler->status({session,key});
      if (!state.suspended && status && status->error.find("budget")!=std::string::npos)
        stop_for_memory(state,status->error);
    }
    offer_slots(); update_message();

  }
  // Retires the layer's submission and body; the canvas shows its untraced content.
  void stop_layer(PathTracerLayerState& state) {
    if (state.submitted) {
      state.retirement=++retirement_serial;
      scheduler->retire({session,state.scope.key},state.retirement);
      layer->retire_body({session,state.scope.key},state.retirement);
      // The queue refuses submissions of the retired number: a resumed layer submits under a new one.
      state.retirement=++retirement_serial;
      state.builder.reset();state.regions.clear();state.ready.reset();state.submitted=false;
    }
    state.suspended=true;
    state.awaiting_first_image=false;state.deferred=false;
  }
  // A held edit is submitted by the redraw that follows the awaited first image, or
  // after kFirstImageWaitSeconds when that image never comes.
  void defer_submission(PathTracerLayerState& state) {
    if (state.deferred) return;
    state.deferred = true;
    const auto remaining = state.submitted_seconds + kFirstImageWaitSeconds - solid::monotonic_seconds();
    QTimer::singleShot(std::chrono::microseconds(std::int64_t(std::ceil(std::max(remaining, 0.0) * 1e6)) + 1000),
        Qt::PreciseTimer, QCoreApplication::instance(), [this, token = std::weak_ptr<bool>(alive)] {
          if (const auto guard = token.lock(); guard && *guard && enabled && refresh) refresh(true);
        });
  }
  bool has_deferred_submission() const {
    return std::ranges::any_of(entries, [](const auto& entry) { return entry.second.deferred; });
  }
  void stop_for_memory(PathTracerLayerState& state,std::string reason) {
    stop_layer(state);
    state.memory_stopped=true;state.error="3D rendering stopped: GPU memory ran out ("+reason+").";
    warn_memory(state.error);
    if (refresh) refresh(true);
  }
  void warn_memory(const std::string& text) {
    if (memory_warned) return;
    memory_warned=true;
    if (memory_full) memory_full(text);
  }
  const core::EvaluatedScene& present(const core::EvaluatedScene& scene, const core::Document& sampled) {
    keep.assign(scene.items.size(), true);
    for (std::size_t i = 0; i < scene.items.size(); ++i)
      if (const auto* solid = core::item_solid(sampled, scene.items[i]); solid &&
          representation.suppresses(PathTracerRepresentation::occurrence(solid->owner, scene.items[i]))) keep[i] = false;
    if (std::ranges::find(keep, false) == keep.end()) { presented.reset(); return scene; }
    presented = solid::filter_scene_items(scene, keep, false); return *presented;
  }
};
PathTracerController::PathTracerController(renderer::NativeCompositionPresenter& presenter,
    std::function<void(bool)> refresh, std::function<void(const std::string&)> report,
    std::function<void(const std::string&)> memory_full)
    : impl_(std::make_unique<Impl>(presenter, std::move(refresh), std::move(report), std::move(memory_full))) {}
PathTracerController::~PathTracerController() = default;
bool PathTracerController::supported() noexcept { return true; }
bool PathTracerController::enabled() const noexcept { return impl_->enabled; }
void PathTracerController::set_enabled(bool enabled) {
  auto& state = *impl_;
  if (state.enabled == enabled) return;
  state.enabled = enabled; state.source = nullptr;
  if (!enabled) {
#ifndef VECTO_GLTF_CANVAS
    state.clear();
#endif
    state.message.clear();
    state.failed = false;
  }
}
PathTracerController::Preview PathTracerController::preview() const noexcept { return impl_->preview; }
void PathTracerController::set_preview(Preview value) {
  auto& state = *impl_;
  value.resolution_divisor = value.resolution_divisor >= 4 ? 4u : value.resolution_divisor >= 2 ? 2u : 1u;
  if (state.preview == value) return;
  state.preview = value;
  if (state.enabled) { state.force_submit = true; if (state.refresh) state.refresh(true); }
}
void PathTracerController::memory_freed() {
  auto& state = *impl_;
  bool stopped{};
  for (auto& [key, entry] : state.entries) { (void)key; stopped = stopped || entry.memory_stopped; entry.memory_stopped = false; }
  state.memory_warned = false;
  if (stopped && state.enabled) { state.force_submit = true; if (state.refresh) state.refresh(true); }
}
const core::EvaluatedScene& PathTracerController::frame(const core::EvaluatedScene& scene, const core::Document& sampled,
    std::span<const ArtboardView> views) {
  auto& state = *impl_;
  if (!state.enabled) {
#ifdef VECTO_GLTF_CANVAS
    if(!state.filament)state.filament=std::make_unique<FilamentLayerController>(state.presenter,state.refresh,state.report,state.memory_full);
    const auto& next = state.filament->frame(scene, sampled, views);
    // Keep the path-traced body and its producer alive while Filament prepares
    // its first complete image. Publishing an empty layer exposes the 2D proxy.
    // A Filament error for this scene means it never becomes ready: switch anyway
    // instead of freezing the stale traced image (the error is reported).
    if (state.filament_presented || state.filament->ready(scene, false) || state.filament->failed() ||
        state.entries.empty() || state.document != sampled.id() ||
        !scene.layers_3d || scene.layers_3d->layers.empty()) {
      state.filament->activate();
      state.filament_presented = true;
      if (!state.entries.empty()) state.clear();
      return next;
    }
    return state.present(scene, sampled);
#else
    return scene;
#endif
  }
  // A playback cache frame shown from its image carries no pixels to trace (see FilamentLayerController::frame).
  if (scene.playback_image) return scene;
  bool changed = state.document != sampled.id() || state.source != &scene || state.source_generation != scene.generation ||
      state.source_identity != scene.paint_identity || state.sampled_revision != sampled.mutation_revision() || state.force_submit ||
      state.has_deferred_submission() || state.objects_pending;
  if (!changed) for (const auto& [key, entry] : state.entries) {
    const auto view = std::ranges::find(views, key.artboard, &ArtboardView::artboard);
    const auto next = view == views.end() ? std::optional<View>{} : view->view;
    if (!next && entry.suspended) continue;
    if ((next && entry.suspended) || next.has_value() != entry.view.has_value() || (next && !same_view(*next, *entry.view))) { changed = true; break; }
  }
  if (changed) {
    state.source = &scene; state.source_generation = scene.generation; state.source_identity = scene.paint_identity;
    state.sampled_revision = sampled.mutation_revision();
    try { state.submit(scene, sampled, views); } catch (const std::exception& error) { state.set_message(error.what(), true); }
  }
#ifdef VECTO_GLTF_CANVAS
  // The reverse switch has the same atomic handoff: retain Filament until the
  // tracer has a complete body, then release the inactive renderer's resources.
  if (state.filament_presented && !ready(scene, false)) return scene;
  state.presenter.set_traced_layer(state.layer);
  state.filament_presented = false;
  state.filament.reset();
#endif
  return state.present(scene, sampled);
}
std::string PathTracerController::message() const {
#ifdef VECTO_GLTF_CANVAS
  if(!impl_->enabled && impl_->filament)return impl_->filament->message();
#endif
  return impl_->enabled ? impl_->message : std::string{};
}
bool PathTracerController::failed() const { return impl_->enabled && impl_->failed; }
bool PathTracerController::ready(const core::EvaluatedScene& scene,[[maybe_unused]] bool settled) const {
#ifdef VECTO_GLTF_CANVAS
  if(!impl_->enabled && impl_->filament)return impl_->filament->ready(scene,settled);
#endif
  if (!impl_->enabled || impl_->failed || impl_->source_generation!=scene.generation || !scene.layers_3d) return false;
  for (const auto& scope:scene.layers_3d->layers) {
    const auto found=impl_->entries.find(scope.key);
    if (found==impl_->entries.end()) return false;
    const auto& state=found->second;
    if (state.suspended || state.dirty || state.builder || !state.ready || !state.error.empty()) return false;
  }
  return !scene.layers_3d->layers.empty();
}
std::string PathTracerController::readiness(const core::EvaluatedScene& scene) const {
#ifdef VECTO_GLTF_CANVAS
  if(!impl_->enabled && impl_->filament)return impl_->filament->message();
#endif
  std::string result="enabled="+std::to_string(impl_->enabled)+" failed="+std::to_string(impl_->failed)+
      " source_generation="+std::to_string(impl_->source_generation)+" scene_generation="+std::to_string(scene.generation)+
      " layers="+std::to_string(scene.layers_3d?scene.layers_3d->layers.size():0)+" entries="+std::to_string(impl_->entries.size())+" message="+impl_->message;
  for (const auto& [key,state]:impl_->entries) {
    (void)key;
    result+=" [submitted="+std::to_string(bool(state.submitted))+
      " ready="+std::to_string(bool(state.ready))+" suspended="+std::to_string(state.suspended)+
      " dirty="+std::to_string(state.dirty)+" builder="+std::to_string(bool(state.builder))+" error="+state.error+"]";
  }
  return result;
}
#else
struct PathTracerController::Impl {};
PathTracerController::PathTracerController(renderer::NativeCompositionPresenter&, std::function<void(bool)>,
    std::function<void(const std::string&)>, std::function<void(const std::string&)>) {}
PathTracerController::~PathTracerController() = default;
bool PathTracerController::supported() noexcept { return false; }
bool PathTracerController::enabled() const noexcept { return false; }
void PathTracerController::set_enabled(bool) {}
PathTracerController::Preview PathTracerController::preview() const noexcept { return {}; }
void PathTracerController::set_preview(Preview) {}
void PathTracerController::memory_freed() {}
const core::EvaluatedScene& PathTracerController::frame(const core::EvaluatedScene& scene, const core::Document&,
    std::span<const ArtboardView>) { return scene; }
std::string PathTracerController::message() const { return {}; }
bool PathTracerController::failed() const { return false; }
bool PathTracerController::ready(const core::EvaluatedScene&, bool) const { return false; }
std::string PathTracerController::readiness(const core::EvaluatedScene&) const { return "Native renderer unavailable"; }
#endif
}
