#include "particles_3d_materials.hpp"
#include "vecto/platform/environment.hpp"
#include "particles_3d_shadow_pass.hpp"
#include "particles_3d_shadows.hpp"
#include "include/core/SkBitmap.h"
#include "../particles_3d_draw.hpp"
#include "../particles_3d_solid_casters.hpp"
#include "../composition_presenter_types.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "particles_3d_vulkan.hpp"
#include "particles_3d_kaleidoscope.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "particles_3d_trails.hpp"
#include "particles_3d_tiles.hpp"
#include "particles_3d_lighting.hpp"
#include "../skia_render_caches.hpp"
#include "../skia_layer_3d_draw.hpp"
#include "../skia_playback_cache.hpp"
#include "../skia_scene_draw_internal.hpp"
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include "../skia_adapter_conversions.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/particles_3d_cache.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkM44.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <bit>
#include <cmath>
#include <deque>
#include <optional>
#include <cstring>

namespace vecto::renderer {
namespace {
// One bounded image per system and presenter. FX can request a body's input repeatedly;
// immutable frame ownership prevents pointer reuse from resurrecting old pixels.
struct PendingCount final {
  std::shared_ptr<particles3d::CounterSnapshot> snapshot;
  std::shared_ptr<const core::Particle3DFrame> frame;
  std::uint64_t submitted{};
};
// A borrowed image's release callback runs after Ganesh finishes all uses. It pins
// the original snapshot and shared two-image reservation beyond Slot/cache recycling.
struct ParticleImageOwner final {
  sk_sp<SkImage> image;
  std::shared_ptr<solid::RenderBudget::Reservation> reservation;
};
sk_sp<SkImage> admitted_snapshot(GrDirectContext* context,const sk_sp<SkSurface>& surface,
    const GrBackendTexture& texture,const std::shared_ptr<solid::RenderBudget::Reservation>& reservation) {
  auto original=surface->makeImageSnapshot();if(!original)return {};
  auto owner=std::make_unique<ParticleImageOwner>(ParticleImageOwner{std::move(original),reservation});
  return SkImages::BorrowTextureFrom(context,texture,kTopLeft_GrSurfaceOrigin,kRGBA_F16_SkColorType,
      kPremul_SkAlphaType,nullptr,[](void* data){delete static_cast<ParticleImageOwner*>(data);},owner.release());
}
bool continues_count(const core::Particle3DFrame& frame,const PendingCount& pending) {
  if(&frame==pending.frame.get())return true;
  return particles3d::compatible_count_history(frame,*pending.frame);
}
struct ParticleImage final {
  std::weak_ptr<const core::Particle3DFrame> frame;
  sk_sp<SkImage> image, coverage;
  std::weak_ptr<const core::Particle3DFrame> request;
  std::shared_ptr<particles3d::State> replay;
  std::weak_ptr<particles3d::State> completed;
  particles3d::Slot* pending{};
  particles3d::Slot* rendering{};
  std::shared_ptr<const core::Particle3DFrame> rendering_frame;
  sk_sp<SkImage> rendering_image,rendering_coverage;
  // Split renders (particles-3d-gltf.md 4.1): the slab behind the 3D Layer's surfaces, and the
  // identity of the surface depth and placement each image was split by (0: unsplit).
  sk_sp<SkImage> behind_image,behind_coverage,rendering_behind_image,rendering_behind_coverage;
  std::uint64_t rendered_depth_key{},rendering_depth_key{};
  std::deque<PendingCount> counts;
  std::optional<std::uint32_t> live_count;
  bool capacity_exhausted{}, replay_active{};
  std::string render_diagnostic;
  particles3d::RenderPath rendered_path{particles3d::RenderPath::tiled};
  std::uint32_t step_ticks{1};
  // Trail segment tile pairs to plan (the last overflowing frame's demand) and the plan
  // of the frame being rendered.
  std::uint64_t trail_pairs{},rendering_pairs{},rendering_trail_pairs{};
  std::uint32_t request_threshold{16777216U}, rendered_threshold{16777216U}, rendering_threshold{16777216U};
  bool request_points{}, rendered_points{}, rendering_points{};
  std::uint32_t rendered_samples{}, rendering_samples{}; // Final-quality output samples; 0 is analytic.
  std::optional<std::chrono::steady_clock::time_point> submitted;
};
struct ParticleImages final {
  std::unordered_map<std::uint64_t,ParticleImage> entries;
  std::uint64_t presented{}, copies{};
  ParticleViewport viewport;
  // The systems this view's last poll drew here. A view that polls (a canvas window) keeps
  // them alive for every view; the playback cache's view never polls.
  std::unordered_set<std::uint64_t> shown;
  bool polled{};
};
struct ParticleViews final {
  std::unordered_map<const void*,ParticleImages> views;
  const void* current{};
  // The frame each checked playback image was drawn from, without its ticks (`history` and
  // `completed_ticks` stand for them), so rendered edits reuse only images of equal input.
  std::unordered_map<std::string,std::shared_ptr<const core::Particle3DFrame>> cached;
};
constexpr std::size_t kCachedImageInputs=4096;
bool same_view(const core::CameraView& a,const core::CameraView& b) {
  return a.lens==b.lens && a.world_to_view==b.world_to_view && a.width==b.width && a.height==b.height && a.clip_depth==b.clip_depth;
}
// Whether two frames are lit alike: the same 3D Layer lights and environment, resolved alike
// (an image drawn while the environment decoded is not reused once it is ready).
bool same_lighting(const core::Particle3DFrame& cached,const core::Particle3DFrame& frame) {
  const auto& a=cached.environment_irradiance;const auto& b=frame.environment_irradiance;
  return cached.lit==frame.lit && cached.lights==frame.lights && cached.environment==frame.environment &&
      (a==b || (a && b && *a==*b));
}
// Whether `cached` (a drawn frame) and `frame` draw the same image: one simulation history through
// the same tick, seen alike, with equal looks and trails. The rest of each frame is render-only.
bool same_image(const core::Particle3DFrame& cached,const core::Particle3DFrame& frame) {
  // Gaussian Splats are a static capture: equal source, settings, placement and view.
  if(cached.splats || frame.splats)
    return cached.splats && frame.splats && cached.splats->source==frame.splats->source &&
        cached.splats->settings==frame.splats->settings && cached.splats->fields==frame.splats->fields &&
        cached.owner==frame.owner && cached.artboard==frame.artboard &&
        cached.board_to_world==frame.board_to_world && same_view(cached.camera,frame.camera) &&
        same_lighting(cached,frame) && cached.shadow_columns==frame.shadow_columns && cached.shadow_key==frame.shadow_key &&
        cached.output_from_local==frame.output_from_local && cached.shutter==frame.shutter &&
        std::ranges::equal(cached.shutter_cameras,frame.shutter_cameras,same_view) &&
        cached.shutter_output_from_local==frame.shutter_output_from_local;
  return cached.history && cached.history==frame.history && cached.completed_ticks==frame.completed_ticks &&
      cached.seconds==frame.seconds && cached.owner==frame.owner && cached.artboard==frame.artboard &&
      cached.board_to_world==frame.board_to_world && same_view(cached.camera,frame.camera) &&
      cached.simulation_start==frame.simulation_start && cached.size==frame.size && cached.intensity==frame.intensity &&
      cached.looks==frame.looks && same_lighting(cached,frame) && cached.origin==frame.origin && cached.output_from_world==frame.output_from_world &&
      cached.output_from_local==frame.output_from_local && cached.shutter==frame.shutter && cached.shadow_key==frame.shadow_key &&
      cached.shadow_surfaces==frame.shadow_surfaces && cached.objects_traced==frame.objects_traced &&
      cached.catchers==frame.catchers &&
      cached.shutter_offset==frame.shutter_offset && std::ranges::equal(cached.shutter_cameras,frame.shutter_cameras,same_view) &&
      cached.shutter_output_from_world==frame.shutter_output_from_world &&
      cached.shutter_output_from_local==frame.shutter_output_from_local && cached.output_samples==frame.output_samples &&
      cached.capacity==frame.capacity && cached.oriented==frame.oriented && cached.events==frame.events && cached.splat_births==frame.splat_births &&
      cached.trails==frame.trails && cached.connects==frame.connects &&
      cached.kaleidoscopes==frame.kaleidoscopes && cached.groups==frame.groups && cached.emitters==frame.emitters &&
      bool(cached.cache)==bool(frame.cache) && (!frame.cache || (cached.cache->file==frame.cache->file &&
      cached.cache->frame==frame.cache->frame && cached.cache->hidden==frame.cache->hidden));
}
ParticleImages& particle_images() {
  auto& runtime=detail::render_caches().get<ParticleViews>();
  return runtime.views[runtime.current];
}
}
void begin_particle_presentation(std::uint64_t presented,const void* presenter,ParticleViewport viewport) {
  auto& runtime=detail::render_caches().get<ParticleViews>();runtime.current=presenter;
  runtime.views[presenter].presented=presented;runtime.views[presenter].viewport=viewport;
}
ParticlePresentationScope::ParticlePresentationScope(std::uint64_t presented,const void* presenter) {
  previous_=detail::render_caches().get<ParticleViews>().current;
  begin_particle_presentation(presented,presenter);
}
ParticlePresentationScope::~ParticlePresentationScope() {
  detail::render_caches().get<ParticleViews>().current=previous_;
}
void forget_particle_presentation(const void* presenter) {
  auto& runtime=detail::render_caches().get<ParticleViews>();
  const auto found=runtime.views.find(presenter);
  if(found!=runtime.views.end()) {
    for(auto& [owner,entry]:found->second.entries) { (void)owner;if(entry.pending)entry.pending->replay_held=false;
      if(entry.rendering)entry.rendering->replay_held=false; }
    runtime.views.erase(found);
  }
  if(runtime.current==presenter)runtime.current=nullptr;
}
namespace {
// Whether a polling view (a canvas window) still draws `owner`.
bool shown_in_any_view(std::uint64_t owner) {
  return std::ranges::any_of(detail::render_caches().get<ParticleViews>().views,[&](const auto& view) {
    return view.second.polled && view.second.shown.contains(owner);
  });
}
// A system left every canvas scene (deleted or hidden): unpin it in every view, the playback
// cache's too, and free its GPU history and idle slots instead of keeping them until the
// next particle frame or document switch. A system another window still shows stays.
void forget_left_systems() {
  std::unordered_set<std::uint64_t> kept;
  for(const auto& [presenter,view]:detail::render_caches().get<ParticleViews>().views) {
    (void)presenter;
    if(view.polled)kept.insert(view.shown.begin(),view.shown.end());
  }
  for(auto& [presenter,view]:detail::render_caches().get<ParticleViews>().views) {
    (void)presenter;
    std::erase_if(view.entries,[&](auto& item) {
      if(kept.contains(item.first))return false;
      if(item.second.pending)item.second.pending->replay_held=false;
      if(item.second.rendering)item.second.rendering->replay_held=false;
      return true;
    });
  }
  std::vector<std::uint64_t> owners(kept.begin(),kept.end());
  detail::render_caches().get<particles3d::Cache>().retain_only(owners);
}
}
void poll_particle_counts(const core::EvaluatedScene& scene,PresenterMetrics& metrics,
    const Layer3DDrawProvider* layers) {
  auto& cache=particle_images();
  detail::render_caches().get<particles3d::Cache>().poll_counters();
  std::unordered_map<std::uint64_t,std::shared_ptr<const core::Particle3DFrame>> active;
  const auto collect=[&](const auto& commands) {
    for(const auto& command:commands)if(command.particles)
      active.emplace(command.particles->owner.handle(),command.particles);
  };
  if(scene.layers_3d) {
    collect(scene.layers_3d->outer_program);
    for(const auto& layer:scene.layers_3d->layers)collect(layer.body_program);
  }
  // The systems these caches draw: those outside 3D Layers, and those of a layer the scene
  // draw draws itself because `layers` has no ready body of it (skia_scope_draw.cpp). A layer
  // with a ready body is drawn by that body's renderer with its own render caches; a system
  // that moved into one (or whose body became ready) would otherwise keep its whole
  // simulation history here as well, a second copy nothing draws.
  std::unordered_set<std::uint64_t> drawn_here;
  if(scene.layers_3d) {
    const auto visit=[&](const auto& self,const std::vector<core::Layer3DPaintCommand>& commands) -> void {
      for(const auto& command:commands) {
        if(command.particles) {
          drawn_here.insert(command.particles->owner.handle());
        }
        if(command.operation!=core::Layer3DPaintOperation::draw_layer) {
          continue;
        }
        const auto& body=scene.layers_3d->layers.at(command.index);
        const auto* prepared=layers?layers->find(body.key):nullptr;
        if(!prepared || prepared->state!=Layer3DBodyState::ready || !prepared->image) {
          self(self,body.body_program);
        }
      }
    };
    visit(visit,scene.layers_3d->outer_program);
  }
  // The viewport's particle preview applies to the scene's systems wherever they are drawn.
  const bool scene_has_particles=!active.empty();
  std::erase_if(active,[&](const auto& item) {
    return !drawn_here.contains(item.first);
  });
  cache.shown.clear();
  for(const auto& [owner,frame]:active) {(void)frame;cache.shown.insert(owner);}
  cache.polled=true;
  metrics.particle_live_count=0;metrics.particle_count_systems=0;metrics.particle_count_pending=false;
  metrics.particle_replay.clear();
  metrics.particle_capacity_exhausted=false;metrics.particle_render_diagnostic.clear();
  // Another view of these caches (the playback cache's) may be the only one that drew it.
  bool left=std::ranges::any_of(detail::render_caches().get<ParticleViews>().views,[&](const auto& view) {
    return std::ranges::any_of(view.second.entries,[&](const auto& entry) {
      return !shown_in_any_view(entry.first);
    });
  });
  for(auto it=cache.entries.begin();it!=cache.entries.end();) {
    auto& entry=it->second;const auto found=active.find(it->first);
    if(found==active.end()) {
      if(entry.pending)entry.pending->replay_held=false;
      if(entry.rendering)entry.rendering->replay_held=false;
      const auto owner=it->first;
      it=cache.entries.erase(it);left=left || !shown_in_any_view(owner);continue;
    }
    // An emptied simulated system; a Gaussian Splat frame never has runs, and its tile render
    // stays pinned until its own draw collects it (another capture's draw would recycle it).
    if(found->second->runs.empty() && !found->second->splats && !found->second->cache) {
      entry.counts.clear();entry.live_count=0;entry.capacity_exhausted=false;entry.replay.reset();
      if(entry.pending)entry.pending->replay_held=false;
      if(entry.rendering)entry.rendering->replay_held=false;
      entry.pending=nullptr;
    }
    for(auto count=entry.counts.begin();count!=entry.counts.end();) {
      if(!continues_count(*found->second,*count) || count->snapshot->failed) {
        count=entry.counts.erase(count);continue;
      }
      if(cache.presented>=count->submitted+2 && count->snapshot->count) {
        entry.live_count=count->snapshot->count;entry.capacity_exhausted=count->snapshot->capacity_exhausted;
        count=entry.counts.erase(count);
      } else ++count;
    }
    if(entry.live_count) {metrics.particle_live_count+=*entry.live_count;++metrics.particle_count_systems;}
    metrics.particle_capacity_exhausted|=entry.capacity_exhausted;
    if(!entry.render_diagnostic.empty())metrics.particle_render_diagnostic=entry.render_diagnostic;
    metrics.particle_count_pending|=!entry.counts.empty() || entry.pending!=nullptr;
    if(entry.replay_active && entry.render_diagnostic.empty() && !found->second->runs.empty() &&
        entry.request.lock()==found->second) {
      // Dispatched states contain their destination tick before GPU completion.
      // Only replay (promoted after fence polling) or a signalled slot is complete.
      auto done=entry.replay?entry.replay->tick:0U;
      for(const auto* slot:{entry.pending,entry.rendering})if(slot &&
          vkGetFenceStatus(slot->state->channels.device,slot->fence)==VK_SUCCESS)
        done=std::max(done,slot->state->tick);
      metrics.particle_replay.push_back({found->second,std::min(done,found->second->completed_ticks),
          found->second->completed_ticks});
    }
    ++it;
  }
  if(left)forget_left_systems();
  metrics.particle_counter_copies=cache.copies;
  metrics.particle_preview_fraction=!scene_has_particles?1.:double(cache.viewport.threshold())/16777216.;
}
bool particles_3d_ready(RenderCaches& caches, GrRecordingContext* recording,
                        std::span<const std::shared_ptr<const core::Particle3DFrame>> frames) {
  const RenderCacheScope scope(caches, recording);
  auto* context = GrAsDirectContext(recording);
  if (!context) return true;
  const auto gpu = find_vulkan_devices(*context);
  if (!gpu || !gpu->queue) return true;
  // The same cache and budget draw_particles_3d() prepares with, so the draw finds them ready.
  auto& cache = detail::render_caches().get<particles3d::Cache>();
  const auto budget = detail::render_caches().render_budget(gpu->render_budget);
  const auto readiness = cache.prepare(*gpu, budget, false);
  if (readiness == particles3d::Cache::Readiness::preparing) return false;
  if (readiness != particles3d::Cache::Readiness::ready) return true;
  bool ready = true;
  for (const auto& frame : frames) {
    if (!frame) continue;
    const auto& capture = frame->splats ? frame->splats->source : frame->splat_births;
    // Every capture starts staging now, not one after another.
    if (capture && !cache.splat_records_staged(capture, false)) ready = false;
    for (const auto& caster : frame->splat_casters)
      if (caster.splats && !cache.splat_records_staged(caster.splats->source, false)) ready = false;
    // A lit body's environment light (particles-3d.md 8.6): decoding starts now, and the body
    // waits for it instead of drawing (and keeping) an image without it.
    if (frame->environment && !frame->environment_irradiance) {
      bool pending = false;
      (void)particles3d::environment_irradiance(*frame->environment, false, pending);
      if (pending) ready = false;
    }
  }
  return ready;
}
namespace {
// draw_particles_3d(), or with `staging` its simulation alone for a 3D Layer's particle shadow
// pass (particles_3d_shadow_pass.hpp): submitted without rendering, the slot then held for the
// draw. `shadows` is the body's shadow pass a draw reads and takes its staged slot from.
bool draw_or_stage(SkCanvas& canvas, const std::shared_ptr<const core::Particle3DFrame>& input, SceneDrawMetrics& metrics,
    bool final_quality, const ParticleSurfaceDepth* surface, const ParticleShadows* shadows,
    detail::ParticleStaging* staging) {
  if (!input) return false;
  // A lit body's environment light (particles-3d.md 8.6) decodes off this thread: until it is
  // ready the body draws without it and asks for another refinement; output waits for it.
  bool environment_pending=false;
  // The system the layer's shadow pass picked to darken its surfaces (8.6) draws a marked copy
  // (the one its staged simulation used).
  const bool darkens_surfaces=shadows && shadows->surfaces && shadows->surfaces==input->owner.handle();
  auto source=particles3d::with_environment(darkens_surfaces?detail::with_shadow_surfaces(input):input,
      final_quality,environment_pending);
  if (environment_pending) metrics.paint_refine_pending=true;
  // A draw reading its 3D Layer's particle shadows (8.6) is an image of those shadows too.
  if (!staging && shadows && shadows->grid &&
      (particles3d::particle_reads_shadows(*source) || particles3d::splat_reads_particle_shadows(*source)))
    source=detail::with_shadow_key(source,shadows->key);
  const auto& frame = *source;
  // VECTO_PARTICLE_DRAW_TRACE: one stderr line per draw: the frame (system, time, history and
  // completed ticks) and what this draw showed: a checked playback image, the retained image,
  // a new render, or the previous image while the simulation catches up (with the source line).
  static const bool draw_trace=vecto::platform::environment_set("VECTO_PARTICLE_DRAW_TRACE");
  const auto trace=[&](const char* outcome,int line=0) {
    if(!draw_trace)return;
    std::fprintf(stderr,"particle-draw owner=%s t=%.4f history=%llu ticks=%u/%zu frame=%p staging=%d surface=%d %s line=%d\n",
        frame.owner.text().substr(0,13).c_str(),frame.seconds,static_cast<unsigned long long>(frame.history),frame.completed_ticks,
        frame.force_ticks.size(),static_cast<const void*>(input.get()),staging?1:0,surface?1:0,outcome,line);
  };
  // Gaussian Splat captures (gaussian-splats.md 5) share this path without a simulation:
  // their records are static, culled, sorted and projected by the tile stages.
  const bool splats=frame.splats!=nullptr;
  // Depth merge (particles-3d-gltf.md 4.1): particle-image pixels map to the surface depth's
  // device pixels through the canvas, the board placement and the image's film scale.
  if (surface && !surface->solids && (!surface->image || surface->size.isEmpty())) surface = nullptr;
  SkMatrix to_surface;std::uint64_t depth_key{};
  if (surface) {
    const double film_width=std::max(1.0,std::ceil(frame.camera.width)),film_height=std::max(1.0,std::ceil(frame.camera.height));
    to_surface=canvas.getTotalMatrix();to_surface.preConcat(detail::sk_matrix(frame.board_to_world));
    to_surface.preScale(float(frame.camera.width/film_width),float(frame.camera.height/film_height));
    if (to_surface.hasPerspective() || !to_surface.isFinite()) surface = nullptr;
    else {
      std::array<float,9> values{};to_surface.get9(values.data());
      depth_key=surface->identity?surface->identity:std::hash<std::uint32_t>{}(surface->image->uniqueID())|1;
      if (surface->solids) depth_key=depth_key*1099511628211ULL^surface->solids->key;
      for (const auto value : values) depth_key=depth_key*1099511628211ULL^std::bit_cast<std::uint32_t>(value);
      for (const auto value : {surface->origin.x(),surface->origin.y(),surface->size.width(),surface->size.height()})
        depth_key=depth_key*1099511628211ULL^std::uint32_t(value);
      depth_key|=1;
    }
  }

  static const auto resolve = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader emission;
      uniform shader coverage;
      half4 main(float2 p) {
        float4 value = emission.eval(p);
        return half4(clamp(value.rgb, float3(0), float3(65504)), clamp(coverage.eval(p).r, 0, 1));
      }
  )")).effect;
  static const auto addition=SkRuntimeEffect::MakeForBlender(SkString(R"(
    half4 main(half4 source, half4 destination) {
      return half4(min(float3(source.rgb)+float3(destination.rgb),float3(65504)),
                   clamp(float(source.a)+float(destination.a),0,1));
    }
  )")).effect;
  // Emission RGB and coverage alpha, ready for the additive blender.
  // Gaussian Splats blended in an sRGB capture's own space (gaussian-splats.md 5.4, Blend
  // Space: Capture) convert the blended body once: unpremultiply, sRGB EOTF, premultiply.
  static const auto resolve_srgb = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader emission;
      uniform shader coverage;
      half4 main(float2 p) {
        float4 value = emission.eval(p);
        float alpha = clamp(coverage.eval(p).r, 0, 1);
        float3 encoded = alpha > 0 ? max(value.rgb, float3(0)) / alpha : float3(0);
        float3 low = encoded / 12.92;
        float3 high = pow((encoded + 0.055) / 1.055, float3(2.4));
        float3 decoded = mix(low, high, step(float3(0.04045), encoded));
        return half4(clamp(decoded * alpha, float3(0), float3(65504)), alpha);
      }
  )")).effect;
  const bool convert_body=splats && core::splat_capture_srgb(frame.splats->settings,*frame.splats->source) &&
      !particles3d::splat_blends_linearised(frame.splats->settings,*frame.splats->source);
  const auto resolved_shader=[&](const sk_sp<SkImage>& image,const sk_sp<SkImage>& coverage,SkSamplingOptions sampling) {
    SkRuntimeShaderBuilder builder(convert_body && resolve_srgb?resolve_srgb:resolve);
    builder.child("emission") = image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,sampling);
    builder.child("coverage") = coverage->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,sampling);
    return builder.makeShader();
  };
  // Draws a `width` x `height` image's shader over the frame's film.
  const auto draw_film=[&](SkPaint paint,int width,int height) {
    if(staging)return true;  // The shadow pass's simulation draws nothing.
    canvas.save();canvas.concat(detail::sk_matrix(frame.board_to_world));
    canvas.scale(float(frame.camera.width / width), float(frame.camera.height / height));
    canvas.drawRect(SkRect::MakeWH(float(width),float(height)),paint);
    canvas.restore();
    return true;
  };
  const auto draw_resolved=[&](sk_sp<SkShader> shader,int width,int height) {
    // Particle emission adds. Gaussian Splats are surfaces: their coverage is exactly 1 - T,
    // so premultiplied "over" lets a front slab hide the meshes drawn under it (5.3).
    SkPaint paint;
    if (splats) paint.setBlendMode(SkBlendMode::kSrcOver);
    else paint.setBlender(addition->makeBlender(nullptr));
    paint.setShader(std::move(shader));
    return draw_film(std::move(paint),width,height);
  };
  // Particle shadows on the 3D Layer's surfaces (8.6): the system the layer's shadow pass picked
  // carries their darkening in its coverage image's green; it composes as black "over" the layer
  // before the system's own additive image, so it darkens the surfaces drawn under the particles.
  static const auto darkening=SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader coverage;
      half4 main(float2 p) {
        return half4(0, 0, 0, clamp(coverage.eval(p).g, 0, 1));
      }
  )")).effect;
  const auto darkening_shader=[&](const sk_sp<SkImage>& coverage,SkSamplingOptions sampling) {
    SkRuntimeShaderBuilder builder(darkening);
    builder.child("coverage") = coverage->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,sampling);
    return builder.makeShader();
  };
  const auto darken=[&](sk_sp<SkShader> shader,int width,int height) {
    SkPaint paint;paint.setBlendMode(SkBlendMode::kSrcOver);paint.setShader(std::move(shader));
    return draw_film(std::move(paint),width,height);
  };
  const bool darkens=frame.shadow_surfaces && !(surface && surface->behind);
  const auto composite = [&](const sk_sp<SkImage>& image,const sk_sp<SkImage>& coverage) {
    if (!resolve || !addition) return false;
    if (darkens && coverage!=nullptr) {
      if (!darkening) return false;
      darken(darkening_shader(coverage,SkSamplingOptions(SkFilterMode::kLinear)),coverage->width(),coverage->height());
    }
    return draw_resolved(resolved_shader(image,coverage,SkSamplingOptions(SkFilterMode::kLinear)),image->width(),image->height());
  };
  // Vectors + Effects keeps one HDR image per frame: emission RGB with coverage
  // alpha, resolved at pixel centers (half the bytes of the paired images every
  // cached frame copies to RAM and disk). Stable system addresses survive
  // unrelated paint traversal changes.
  // Keyed by the system alone, so FX drawing it as their input share the image. Rendered edits
  // keep it (checked): an FX edit draws the particles cached for an equal frame instead of
  // replaying the simulation.
  const auto address=std::to_string(frame.owner.handle());
  const std::uint32_t requested_samples=final_quality?frame.output_samples:0;
  const auto cache_address=std::string(core::kPlaybackCheckedAddress)+"particle:"+address+
      (requested_samples?":samples:"+std::to_string(requested_samples):"")+
      // A split draw caches each slab by the surface depth it was split at.
      (surface?":surface:"+std::to_string(depth_key)+(surface->behind?":behind":":front"):"");
  PlaybackEffect particle_cache(0,0,cache_address,true);
  // The surfaces' darkening (8.6) is kept beside it as a black image of that coverage.
  std::optional<PlaybackEffect> surface_cache;
  if(darkens)surface_cache.emplace(0,0,cache_address+":darkening",true);
  auto& cached_inputs=detail::render_caches().get<ParticleViews>().cached;
  if(!staging && particle_cache.active()) {
    const auto drawn=cached_inputs.find(particle_cache.key());
    if(drawn==cached_inputs.end() || !same_image(*drawn->second,frame)) {
      particle_cache.discard();
      if(surface_cache)surface_cache->discard();
      if(drawn!=cached_inputs.end())cached_inputs.erase(drawn);
    } else if(const auto shadow=surface_cache?surface_cache->find():nullptr; !surface_cache || shadow) {
      if(const auto cached=particle_cache.find()) {
        trace("checked-playback-image");
        if (!resolve || !addition) return false;
        const SkSamplingOptions linear(SkFilterMode::kLinear);
        if(shadow)darken(shadow->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,linear),shadow->width(),shadow->height());
        return draw_resolved(cached->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,linear),cached->width(),cached->height());
      }
    }
  }
  // A split draw shows the requested slab; an unsplit image (provisional) is wholly in front.
  const auto draw_slab=[&](const sk_sp<SkImage>& image,const sk_sp<SkImage>& coverage,
      const sk_sp<SkImage>& behind,const sk_sp<SkImage>& behind_coverage) {
    if(surface && surface->behind)return behind && behind_coverage?composite(behind,behind_coverage):true;
    return composite(image,coverage);
  };
  const auto complete=[&](const sk_sp<SkImage>& image,const sk_sp<SkImage>& coverage,
      const sk_sp<SkImage>& behind,const sk_sp<SkImage>& behind_coverage) {
    if(particle_cache.active() && resolve) {
      auto* context=GrAsDirectContext(detail::render_context());
      auto target=context?SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,
          SkImageInfo::Make(image->width(),image->height(),kRGBA_F16_SkColorType,kPremul_SkAlphaType)):nullptr;
      if(target) {
        // The cached image is the slab this draw shows; an unsplit image has nothing behind.
        const bool behind_slab=surface && surface->behind;
        const auto& slab=behind_slab?behind:image;const auto& slab_coverage=behind_slab?behind_coverage:coverage;
        target->getCanvas()->clear(SK_ColorTRANSPARENT);
        if(slab && slab_coverage) {
          SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(resolved_shader(slab,slab_coverage,SkSamplingOptions()));
          target->getCanvas()->drawRect(SkRect::MakeWH(float(image->width()),float(image->height())),paint);
        }
        particle_cache.retain(target->makeImageSnapshot());
        if(surface_cache && darkening && coverage) {
          auto shadow=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,
              SkImageInfo::Make(coverage->width(),coverage->height(),kRGBA_F16_SkColorType,kPremul_SkAlphaType));
          if(shadow) {
            SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(darkening_shader(coverage,SkSamplingOptions()));
            shadow->getCanvas()->drawRect(SkRect::MakeIWH(coverage->width(),coverage->height()),paint);
            surface_cache->retain(shadow->makeImageSnapshot());
          }
        }
        if(cached_inputs.size()>=kCachedImageInputs)cached_inputs.clear();
        auto inputs=std::make_shared<core::Particle3DFrame>(frame);inputs->runs={};inputs->force_ticks={};
        cached_inputs.insert_or_assign(particle_cache.key(),std::move(inputs));
      }
    }
    return draw_slab(image,coverage,behind,behind_coverage);
  };
  auto& image_cache=particle_images();
  auto& images=image_cache.entries;
  for(auto it=images.begin();it!=images.end();) {
    if(it->first!=frame.owner.handle() && it->second.request.expired()) {
      if(it->second.pending)it->second.pending->replay_held=false;
      if(it->second.rendering)it->second.rendering->replay_held=false;
      it=images.erase(it);
    } else ++it;
  }
  auto& retained=images[frame.owner.handle()];
  const bool progressive=detail::progressive_draw_active();
  const auto viewport=progressive?image_cache.viewport:ParticleViewport{};
  const auto threshold=viewport.threshold();const bool points=viewport.mode==ParticleViewport::Mode::points;
  const std::uint32_t samples=points?0:requested_samples;
  // Background cache warming may wait for this frame's GPU work until its draw deadline
  // instead of retrying on a later idle tick; live presentations never block on it.
  const auto fence_ready=[](VkDevice device,VkFence fence) {
    if(vkGetFenceStatus(device,fence)==VK_SUCCESS)return true;
    const auto deadline=detail::progressive_draw_deadline();
    if(!deadline || !detail::progressive_gpu_wait_allowed())return false;
    const auto remaining=std::chrono::duration_cast<std::chrono::nanoseconds>(*deadline-std::chrono::steady_clock::now()).count();
    return remaining>0 && vkWaitForFences(device,1,&fence,VK_TRUE,std::uint64_t(remaining))==VK_SUCCESS;
  };
  const auto provisional=[&](int line) {
    trace(retained.image?"previous-image":"no-image-yet",line);
    metrics.paint_refine_pending=true;
    ++metrics.provisional_effect_stages;
    return retained.image?draw_slab(retained.image,retained.coverage,retained.behind_image,retained.behind_coverage):true;
  };
  // Complete the last submitted image before advancing the request. Playback may
  // change source every presentation; dropping these completions would starve it.
  const auto finish_render=[&]() -> int {
    if(!retained.rendering)return 1;
    auto& pending=*retained.rendering;const auto device=pending.tiles->device;
    if(!fence_ready(device,pending.fence)) {
      if(progressive)return 0;
      const auto wait_start=std::chrono::steady_clock::now();
      if(vkWaitForFences(device,1,&pending.fence,VK_TRUE,UINT64_MAX)!=VK_SUCCESS)return -1;
      pending.blocking_wait_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-wait_start).count();
      ++pending.blocking_waits;
    }
    void* data{};std::array<std::uint32_t,4> status{1,0,0,0};
    if(vkMapMemory(device,pending.tiles->status.memory,0,16,0,&data)==VK_SUCCESS) {
      std::memcpy(status.data(),data,16);vkUnmapMemory(device,pending.tiles->status.memory);
    }
    pending.replay_held=false;retained.rendering=nullptr;
    // Trail segments have no a-priori screen bound: plan the reported pairs and render again.
    const auto planned_body=retained.rendering_pairs-retained.rendering_trail_pairs;
    if(status[0] && status[2]>retained.rendering_pairs && retained.rendering_frame && retained.rendering_frame->splats) {
      // Splats: plan the reported pairs with headroom and render once more.
      retained.trail_pairs=std::uint64_t(status[2])+status[2]/4;
      retained.rendering_frame.reset();retained.rendering_image.reset();retained.rendering_coverage.reset();retained.rendering_behind_image.reset();retained.rendering_behind_coverage.reset();return 2;
    }
    if(status[0] && status[2]>retained.rendering_pairs && retained.rendering_frame &&
        (!retained.rendering_frame->trails.empty() || !retained.rendering_frame->connects.empty() ||
         particles3d::splat_look_pairs(*retained.rendering_frame))) {
      const auto demand=std::uint64_t(status[2])-std::min<std::uint64_t>(planned_body,status[2]);
      retained.trail_pairs=demand+demand/8;
      retained.rendering_frame.reset();retained.rendering_image.reset();retained.rendering_coverage.reset();retained.rendering_behind_image.reset();retained.rendering_behind_coverage.reset();return 2;
    }
    if(status[0]) {
      retained.rendering_frame.reset();retained.rendering_image.reset();retained.rendering_coverage.reset();retained.rendering_behind_image.reset();retained.rendering_behind_coverage.reset();
      retained.render_diagnostic="Particle tile allocation overflow; image rejected. Reduce particle count, Look size or output resolution.";return -1;
    }
    // Connect (8.9): a dense cloud let some particles search only part of their neighbourhood.
    if(status[3])retained.render_diagnostic="Connect: "+std::to_string(status[3])+
        " particles have more neighbours within Connection Distance than are searched, so they may miss nearer lines. Reduce Connection Distance or particle density.";
    // Kaleidoscope (8.10): stacked copies past the limits were left out.
    if(retained.render_diagnostic.empty() && retained.rendering_frame)
      retained.render_diagnostic=particles3d::kaleidoscope_plan(*retained.rendering_frame).diagnostic;
    retained.frame=retained.rendering_frame;retained.rendering_frame.reset();
    retained.rendered_threshold=retained.rendering_threshold;retained.rendered_points=retained.rendering_points;
    retained.rendered_samples=retained.rendering_samples;
    retained.image=std::move(retained.rendering_image);retained.coverage=std::move(retained.rendering_coverage);
    retained.behind_image=std::move(retained.rendering_behind_image);retained.behind_coverage=std::move(retained.rendering_behind_coverage);
    retained.rendered_depth_key=retained.rendering_depth_key;
    retained.completed=pending.state;retained.replay.reset();retained.replay_active=false;retained.rendered_path=particles3d::RenderPath::tiled;return 1;
  };
  const auto finished=finish_render();if(finished<0)return false;if(!finished)return provisional(__LINE__);
  if(retained.request.lock()!=source || retained.request_threshold!=threshold || retained.request_points!=points) {
    const auto prior=retained.pending?retained.pending->state:
        (retained.replay?retained.replay:retained.completed.lock());
    const bool continues=!splats && !frame.cache && prior && (prior->preview_threshold==threshold || prior->preview_threshold==16777216U) && particles3d::compatible_history(frame,*prior) &&
        particles3d::bounded_continuation(frame,*prior);
    if(!continues) {
      if(retained.pending)retained.pending->replay_held=false;
      retained.pending=nullptr;retained.replay.reset();retained.step_ticks=1;
    }
    if(continues && !retained.pending)retained.replay=prior;
    retained.request=source;retained.request_threshold=threshold;retained.request_points=points;retained.submitted.reset();retained.replay_active=false;
  }
  auto& renderer_cache=detail::render_caches().get<particles3d::Cache>();
  if(!staging && retained.image && retained.frame.lock()==source && retained.rendered_threshold==threshold && retained.rendered_points==points &&
      retained.rendered_samples==samples && retained.rendered_path==renderer_cache.render_path &&
      retained.rendered_depth_key==depth_key) {
    trace("retained-image");
    return complete(retained.image,retained.coverage,retained.behind_image,retained.behind_coverage);
  }
  retained.render_diagnostic.clear();
  // Nothing born yet, or a disk cache showing no particles at this time (7.7).
  if((frame.runs.empty() && !splats && !frame.cache) || (frame.cache && frame.cache->hidden)) {
    if(staging)staging->empty=true;  // Nothing casts: the shadow pass is complete without it.
    retained.counts.clear();retained.live_count=0;retained.capacity_exhausted=false;
    if(retained.pending)retained.pending->replay_held=false;
    retained.pending=nullptr;retained.replay.reset();retained.completed.reset();
    retained.image.reset();retained.coverage.reset();retained.behind_image.reset();retained.behind_coverage.reset();retained.frame.reset();
    particle_cache.retain_children();
    if(surface_cache)surface_cache->retain_children();
    return true;
  }
  if(progressive && retained.submitted==detail::progressive_draw_deadline())return provisional(__LINE__);
  auto* context=GrAsDirectContext(detail::render_context());
  if(!context) return false;
  const auto gpu=find_vulkan_devices(*context);if(!gpu || !gpu->queue) return false;
  auto& cache=detail::render_caches().get<particles3d::Cache>();
  // The first use compiles the particle pipelines off this thread; interactive frames show
  // the last image meanwhile and the canvas announces the one-time preparation.
  const auto readiness=cache.prepare(*gpu,detail::render_caches().render_budget(gpu->render_budget),!progressive);
  if(readiness==particles3d::Cache::Readiness::preparing)return provisional(__LINE__);
  if(readiness!=particles3d::Cache::Readiness::ready)return false;
  // A Material on particles (shader-graph.md SG-005): its pipeline variants compile off this
  // thread the first time; interactive frames keep the last image meanwhile.
  if(particles3d::particle_materials(frame) &&
      cache.prepare_materials(!progressive)==particles3d::Cache::Readiness::preparing)return provisional(__LINE__);
  // A capture's first display stages its records on a worker; interactive frames keep the
  // last image meanwhile.
  if(const auto& capture=splats?frame.splats->source:frame.splat_births;
      capture && !cache.splat_records_staged(capture,!progressive))return provisional(__LINE__);
  // So do the other captures casting into its 3D Layer's shadow grid (GS-007).
  for(const auto& caster:frame.splat_casters)
    if(caster.splats && !cache.splat_records_staged(caster.splats->source,!progressive))return provisional(__LINE__);
  // A disk cache record (7.7) is read and staged on a worker; interactive frames keep the last image.
  if(frame.cache && !cache.cache_record_staged(frame,!progressive))return provisional(__LINE__);
  if(retained.pending) {
    if(!fence_ready(gpu->device,retained.pending->fence)) {
      if(progressive)return provisional(__LINE__);
      if(vkWaitForFences(gpu->device,1,&retained.pending->fence,VK_TRUE,UINT64_MAX)!=VK_SUCCESS)return false;
    }
    std::array<std::uint64_t,2> timestamps{};
    if(retained.pending->timing && vkGetQueryPoolResults(gpu->device,retained.pending->timing,0,2,
        sizeof(timestamps),timestamps.data(),sizeof(std::uint64_t),VK_QUERY_RESULT_64_BIT)==VK_SUCCESS) {
      const double elapsed=double((timestamps[1]-timestamps[0])&cache.timestamp_mask)*cache.timestamp_period*1e-6;
      metrics.particle_replay_gpu_ms=std::max(metrics.particle_replay_gpu_ms,elapsed);
      if(elapsed>0)retained.step_ticks=std::uint32_t(std::clamp(
          double(retained.step_ticks)*1.5/elapsed,1.,60.));
    }
    retained.replay=retained.pending->state;
    retained.pending->replay_held=false;retained.pending=nullptr;
  }
  // A slot the 3D Layer's shadow pass simulated this frame in (8.6): this draw renders it.
  auto* adopted=!staging && shadows?shadows->take(frame.owner.handle(),input.get(),threshold):nullptr;
  auto* slot=adopted?adopted:cache.acquire();if(!slot) return progressive?provisional(__LINE__):false;
  VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if(adopted && vkResetCommandBuffer(slot->command,0)!=VK_SUCCESS)return false;
  const auto command=slot->command;
  if(vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS)return false;
  if(adopted) {
    // After the staged simulation and the layer's grid, both submitted earlier on this queue.
    VkMemoryBarrier earlier{};earlier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    earlier.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;earlier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&earlier,0,nullptr,0,nullptr);
  }
  if(!staging && shadows && shadows->grid &&
      (particles3d::particle_reads_shadows(frame) || particles3d::splat_reads_particle_shadows(frame)))
    slot->particle_shadows=shadows->grid;
  // A capture's first frame records its upload; a failure before submission discards it.
  // Other captures' records a layer shadow grid uploaded (slot->shadow_uploads) likewise.
  struct SplatUpload final {
    particles3d::Cache* cache{};const core::GaussianSplatSource* source{};bool submitted{};
    particles3d::Cache* owner{};particles3d::Slot* slot{};
    std::uint64_t cache_record{}; // A disk cache record's first upload (7.7), by System.
    ~SplatUpload(){
      if(submitted)return;
      if(owner && cache_record)owner->discard_cache_record(cache_record);
      if(cache)cache->discard_splats(source);
      if(owner && slot)for(const auto* caster:slot->shadow_uploads)owner->discard_splats(caster);
    }
  } splat_upload;
  splat_upload.owner=&cache;splat_upload.slot=slot;
  if(adopted) {
    // Simulated and compacted by the shadow pass's submission.
  } else if(splats) {
    if(cache.render_path!=particles3d::RenderPath::tiled)return false;
    // The render time includes the Field and shadow-grid pre-passes prepare_splats records.
    if(slot->timing){vkCmdResetQueryPool(command,slot->timing,0,3);
      vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,slot->timing,0);
      vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,slot->timing,1);}
    bool uploaded=false;
    if(!cache.prepare_splats(*slot,frame,retained.render_diagnostic,uploaded))return false;
    // Arm the guard in place: assigning a temporary guard would run its destructor at once
    // and discard the upload, so every later frame uploaded the whole capture again.
    if(uploaded) {
      splat_upload.cache=&cache;
      splat_upload.source=frame.splats->source.get();
    }
  } else if(frame.cache) {
    bool uploaded=false;
    const bool replayed=cache.replay_cache(*slot,source,retained.render_diagnostic,uploaded);
    if(uploaded)splat_upload.cache_record=frame.owner.handle();
    if(!replayed)return false;
    if(!cache.compact(*slot,progressive || cache.qualification_counter_snapshot))return false;
  } else {
  // Emit From Splats (gaussian-splats.md 8): the births read the capture's static records.
  if(frame.splat_births) {
    bool uploaded=false;
    if(cache.render_path!=particles3d::RenderPath::tiled)return false;
    if(!cache.prepare_splat_births(*slot,frame,retained.render_diagnostic,uploaded))return false;
    if(uploaded){splat_upload.cache=&cache;splat_upload.source=frame.splat_births.get();}
  }
  if(!cache.simulate(*slot,source,retained.replay,progressive?retained.step_ticks:UINT32_MAX,threshold))return false;
  const auto target_tick=frame.completed_ticks;
  retained.replay_active|=slot->simulated_ticks>0;
  if(slot->state->tick<target_tick) {
    if(vkEndCommandBuffer(command)!=VK_SUCCESS)return false;
    VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount=1;submit.pCommandBuffers=&command;
    if(vkQueueSubmit(gpu->queue,1,&submit,slot->fence)!=VK_SUCCESS)return false;
    slot->pending=true;slot->replay_held=true;retained.pending=slot;splat_upload.submitted=true;
    retained.submitted=detail::progressive_draw_deadline();
    return provisional(__LINE__);
  }
  if(!cache.compact(*slot,progressive || cache.qualification_counter_snapshot))return false;
  }
  if(staging) {
    // The shadow pass (8.6): submit the simulation now; the draw records its render into the
    // slot's other command buffer, after the layer's grid.
    if(!slot->second_command) {
      VkCommandBufferAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      allocation.commandPool=cache.commands;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;
      if(vkAllocateCommandBuffers(gpu->device,&allocation,&slot->second_command)!=VK_SUCCESS)return false;
    }
    if(vkEndCommandBuffer(command)!=VK_SUCCESS)return false;
    VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount=1;submit.pCommandBuffers=&command;
    if(vkQueueSubmit(gpu->queue,1,&submit,VK_NULL_HANDLE)!=VK_SUCCESS)return false;
    splat_upload.submitted=true;
    std::swap(slot->command,slot->second_command);
    slot->staged=detail::next_shadow_token();slot->replay_held=true;
    staging->slot=slot;staging->token=slot->staged;staging->source=source;staging->threshold=threshold;
    staging->state_seconds=frame.cache?slot->state->cache_seconds:
        slot->state->tick?frame.force_ticks[slot->state->tick-1].end:frame.simulation_start;
    return true;
  }
  const double width=frame.camera.width,height=frame.camera.height;
  if(!(width>0 && height>0)) return false;
  VkPhysicalDeviceProperties limits{};vkGetPhysicalDeviceProperties(gpu->physical,&limits);
  if(!std::isfinite(width) || !std::isfinite(height) ||
      std::ceil(width)>limits.limits.maxImageDimension2D || std::ceil(height)>limits.limits.maxImageDimension2D) {
    retained.render_diagnostic="Particle output exceeds the GPU image limit; reduce output resolution.";return false;
  }
  const auto w=std::uint32_t(std::max(1.0,std::ceil(width)));
  const auto h=std::uint32_t(std::max(1.0,std::ceil(height)));
  const auto lens=core::camera_intrinsics(frame.camera);
  auto origin=core::SpatialMatrix{};
  origin.m[3]=frame.origin.x;origin.m[7]=frame.origin.y;origin.m[11]=frame.origin.z;
  const auto& m=core::compose(frame.camera.world_to_view,origin).m;
  particles3d::Push p;
  for(unsigned i=0;i<4;++i) {
    p.w[i]=float(lens.orthographic?(i==3?1:0):m[8+i]);p.depth[i]=float(m[8+i]);
    p.x[i]=float(2*lens.fx/width*m[i]+(2*lens.cx/width-1)*p.w[i]);
    p.y[i]=float(2*lens.fy/height*m[4+i]+(2*lens.cy/height-1)*p.w[i]);
  }
  // The time the state was simulated to: a replayed record's own, else the last tick's end.
  const double state_seconds=frame.cache?slot->state->cache_seconds:
      slot->state->tick?frame.force_ticks[slot->state->tick-1].end:frame.simulation_start;
  p.emission={float(frame.seconds),float(state_seconds),0,0};
  p.ids={slot->state->count,slot->state->count,slot->state->tick,slot->table_ticks};
  // Kaleidoscope copies (8.10): the depth sort and the tiles draw every copy of every slot.
  const auto copies=particles3d::kaleidoscope_plan(frame).copies;
  if(std::uint64_t(slot->state->count)*copies>particles3d::kKaleidoscopeHandleLimit) {
    retained.render_diagnostic="Kaleidoscope: "+std::to_string(slot->state->count)+" particle slots times "+std::to_string(copies)+
        " copies exceed the "+std::to_string(particles3d::kKaleidoscopeHandleLimit)+" drawable copies. Reduce the particle count or the copies.";
    return false;
  }
  const auto sources=slot->state->count*copies;
  p.clip={float(frame.camera.clip_depth?frame.camera.near_depth():-1e30),float(frame.camera.clip_depth?frame.camera.far_depth():1e30),float(1./w),float(1./h)};
  p.look={float(w/width),float(h/height),0,points?1.f:0.f};
  std::optional<particles3d::TilePlan> tile;
  // Only the tiled path splits at the surface depth; Points draw unsplit, wholly in front.
  const bool split=surface && cache.render_path==particles3d::RenderPath::tiled && !points;
  const std::uint64_t image_bytes=std::uint64_t(w)*h*(split?40:16);
  if(cache.render_path==particles3d::RenderPath::tiled) {
    // Splat looks start from four pairs per particle, as Gaussian Splat captures do.
    const bool splat_look=particles3d::splat_look_pairs(frame);
    const bool segments=!frame.trails.empty() || !frame.connects.empty();
    const auto trail_pairs=!segments && !splat_look?0:std::max(retained.trail_pairs,
        (!segments?0:particles3d::trail_pair_estimate(frame,sources))+(splat_look?4*std::uint64_t(sources):0));
    // Splats have no a-priori tile bound: plan the pairs the last overflow reported, else
    // four per splat (`trail_pairs` holds a splat frame's demand).
    tile=splats?particles3d::splat_tile_plan(frame,slot->state->count,w,h,
            std::max<std::uint64_t>(retained.trail_pairs,4*std::uint64_t(slot->state->count)),samples,split):
        particles3d::tile_plan(frame,sources,w,h,points,samples,trail_pairs,split);
    if(tile){retained.rendering_pairs=tile->pairs;retained.rendering_trail_pairs=points || splats?0:trail_pairs;}
    if(!tile){retained.render_diagnostic="Particle tile count exceeds GPU addressing; reduce count, size or output resolution.";return false;}
    const auto initialization=cache.tile_initialization_bytes(*tile);
    const auto required=tile->bytes()+initialization[0]+image_bytes+80+8*std::uint64_t(sources)+64*((std::uint64_t(sources)+255)/256);
    cache.evict_history_for(required);
    const auto available=cache.available_image_bytes();
    if(initialization[1]>cache.available_staging_bytes()) {
      retained.render_diagnostic="Particle depth-of-field table upload needs "+std::to_string(initialization[1])+
          " staging bytes; "+std::to_string(cache.available_staging_bytes())+" available.";return false;
    }
    if(required>available || std::max({tile->metadata_bytes,tile->pair_bytes,tile->partial_bytes,tile->pixel_bytes,tile->connect_bytes})>limits.limits.maxStorageBufferRange) {
      retained.render_diagnostic="Particle rendering needs "+std::to_string(required)+" bytes; "+std::to_string(available)+
          " budget bytes available, GPU buffer limit "+std::to_string(limits.limits.maxStorageBufferRange)+
          ". Reduce particle count, Look size or output resolution.";return false;
    }
  } else {
    cache.evict_history_for(std::uint64_t(w)*h*16+80+8*std::uint64_t(sources)+
        64*((std::uint64_t(sources)+255)/256));
  }
  const auto allocation_failure=[&](std::uint64_t required) {
    retained.render_diagnostic="Particle rendering allocation needs "+std::to_string(required)+" bytes; "+
        std::to_string(cache.available_image_bytes())+" budget bytes remain. Reduce particle count, Look size or output resolution.";return false;
  };
  if(!splats && !cache.sort_depth(*slot,p))
    return allocation_failure(80+8*std::uint64_t(sources)+64*((std::uint64_t(sources)+255)/256));
  if(!cache.admit_images(*slot,std::size_t(image_bytes)))return allocation_failure(image_bytes);
  slot->output=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,
      SkImageInfo::Make(int(w),int(h),kRGBA_F16_SkColorType,kPremul_SkAlphaType),
      0,kTopLeft_GrSurfaceOrigin,nullptr);
  slot->coverage=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,
      SkImageInfo::Make(int(w),int(h),kRGBA_F16_SkColorType,kPremul_SkAlphaType),0,kTopLeft_GrSurfaceOrigin,nullptr);
  if(!slot->output || !slot->coverage)return allocation_failure(image_bytes);
  auto texture=SkSurfaces::GetBackendTexture(slot->output.get(),SkSurfaces::BackendHandleAccess::kDiscardWrite);
  auto coverage_texture=SkSurfaces::GetBackendTexture(slot->coverage.get(),SkSurfaces::BackendHandleAccess::kDiscardWrite);
  // Split renders: the behind slab's targets, and the surface depth resampled to this particle
  // image by nearest texel (packed bits copy exactly) through the canvas mapping.
  GrBackendTexture behind_texture,behind_coverage_texture,depth_texture;
  if(split) {
    const auto info=SkImageInfo::Make(int(w),int(h),kRGBA_F16_SkColorType,kPremul_SkAlphaType);
    slot->behind_output=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,info,0,kTopLeft_GrSurfaceOrigin,nullptr);
    slot->behind_coverage=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,info,0,kTopLeft_GrSurfaceOrigin,nullptr);
    slot->depth=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,info,0,kTopLeft_GrSurfaceOrigin,nullptr);
    if(!slot->behind_output || !slot->behind_coverage || !slot->depth)return allocation_failure(image_bytes);
    static const auto resample=SkRuntimeEffect::MakeForShader(SkString(R"(
        uniform shader depth;
        uniform float3x3 toSurface;
        uniform float2 origin;
        uniform float2 size;
        half4 main(float2 q) {
          float3 d = toSurface * float3(q, 1);
          float2 at = d.xy / d.z;
          if (at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y) return half4(0);
          return depth.eval(origin + floor(at) + 0.5);
        }
    )")).effect;
    if(!resample)return false;
    // A traced region's solids are rasterized into the depth image below instead (P3D-006 C).
    if(!surface->solids) {
      SkRuntimeShaderBuilder builder(resample);
      builder.child("depth")=surface->image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kNearest));
      builder.uniform("toSurface")=to_surface;
      builder.uniform("origin")=SkV2{float(surface->origin.x()),float(surface->origin.y())};
      builder.uniform("size")=SkV2{float(surface->size.width()),float(surface->size.height())};
      SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(builder.makeShader());
      slot->depth->getCanvas()->drawRect(SkRect::MakeIWH(int(w),int(h)),paint);
    }
    behind_texture=SkSurfaces::GetBackendTexture(slot->behind_output.get(),SkSurfaces::BackendHandleAccess::kDiscardWrite);
    behind_coverage_texture=SkSurfaces::GetBackendTexture(slot->behind_coverage.get(),SkSurfaces::BackendHandleAccess::kDiscardWrite);
    depth_texture=SkSurfaces::GetBackendTexture(slot->depth.get(),SkSurfaces::BackendHandleAccess::kFlushRead);
  }
  context->flushAndSubmit();
  GrVkImageInfo target{},coverage_target{};
  if(!GrBackendTextures::GetVkImageInfo(coverage_texture,&coverage_target))return false;
  if(!GrBackendTextures::GetVkImageInfo(texture,&target) || target.fFormat!=VK_FORMAT_R16G16B16A16_SFLOAT) return false;
  VkMemoryRequirements emission_memory{},coverage_memory{};
  vkGetImageMemoryRequirements(gpu->device,target.fImage,&emission_memory);
  vkGetImageMemoryRequirements(gpu->device,coverage_target.fImage,&coverage_memory);
  GrVkImageInfo behind_target{},behind_coverage_target{},depth_target{};
  particles3d::SplitTargets split_targets;
  std::uint64_t split_memory{};
  if(split) {
    if(!GrBackendTextures::GetVkImageInfo(behind_texture,&behind_target) || !GrBackendTextures::GetVkImageInfo(behind_coverage_texture,&behind_coverage_target) ||
        !GrBackendTextures::GetVkImageInfo(depth_texture,&depth_target) || !(behind_target.fImageUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ||
        !(behind_coverage_target.fImageUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || !(depth_target.fImageUsageFlags&VK_IMAGE_USAGE_SAMPLED_BIT))return false;
    for(const auto image:{behind_target.fImage,behind_coverage_target.fImage,depth_target.fImage}) {
      VkMemoryRequirements memory{};vkGetImageMemoryRequirements(gpu->device,image,&memory);split_memory+=memory.size;
    }
    VkImageViewCreateInfo view{};view.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;view.viewType=VK_IMAGE_VIEW_TYPE_2D;
    view.image=depth_target.fImage;view.format=depth_target.fFormat;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    if(vkCreateImageView(gpu->device,&view,nullptr,&slot->depth_view)!=VK_SUCCESS)return false;
    if(surface->solids) {
      if(!(depth_target.fImageUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
          !cache.record_solid_depth(*slot,surface->solids,frame.camera,w,h,depth_target.fImage,depth_target.fImageLayout,
              retained.render_diagnostic))return false;
    } else {
      VkImageMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      barrier.oldLayout=depth_target.fImageLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.image=depth_target.fImage;
      barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
      barrier.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
      vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    }
    split_targets={behind_target.fImage,behind_coverage_target.fImage,slot->depth_view};
  }
  if(!cache.admit_images(*slot,std::size_t(emission_memory.size+coverage_memory.size+split_memory)))
    return allocation_failure(emission_memory.size+coverage_memory.size+split_memory);
  if(tile) {
    // Sprite artwork (particles-3d.md 8.3), rasterized only when it changes.
    std::string sprite_diagnostic;
    if(!cache.prepare_sprites(*slot,*context,frame,std::sqrt(p.look[0]*p.look[1]),sprite_diagnostic)) {
      retained.render_diagnostic=sprite_diagnostic.empty()?"Sprite atlas allocation failed.":sprite_diagnostic;return false;
    }
    if(!(target.fImageUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || !(coverage_target.fImageUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ||
        coverage_target.fFormat!=VK_FORMAT_R16G16B16A16_SFLOAT ||
        !cache.render_tiles(*slot,p,*tile,target.fImage,coverage_target.fImage,split_targets)) {
      const auto initialization=cache.tile_initialization_bytes(*tile);
      allocation_failure(tile->bytes()+initialization[0]);
      if(initialization[1])retained.render_diagnostic+=" DoF initialization also needs "+std::to_string(initialization[1])+
          " staging payload bytes (driver allocation alignment may add overhead).";
      return false;
    }
  } else {
  VkImageViewCreateInfo view{};view.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  view.image=target.fImage;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=target.fFormat;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  if(vkCreateImageView(gpu->device,&view,nullptr,&slot->view)!=VK_SUCCESS) return false;
  view.image=coverage_target.fImage;
  if(vkCreateImageView(gpu->device,&view,nullptr,&slot->coverage_view)!=VK_SUCCESS)return false;
  const std::array views{slot->view,slot->coverage_view};
  VkFramebufferCreateInfo fb{};fb.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
  fb.renderPass=cache.render_pass;fb.attachmentCount=2;fb.pAttachments=views.data();fb.width=w;fb.height=h;fb.layers=1;
  if(vkCreateFramebuffer(gpu->device,&fb,nullptr,&slot->framebuffer)!=VK_SUCCESS) return false;
  VkImageMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout=target.fImageLayout;barrier.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
  barrier.image=target.fImage;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  barrier.srcAccessMask=target.fImageLayout==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  barrier.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&barrier);
  barrier.image=coverage_target.fImage;barrier.oldLayout=coverage_target.fImageLayout;
  barrier.srcAccessMask=coverage_target.fImageLayout==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&barrier);
  const std::array<VkClearValue,2> clears{};
  VkRenderPassBeginInfo pass{};pass.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  pass.renderPass=cache.render_pass;pass.framebuffer=slot->framebuffer;pass.renderArea.extent={w,h};pass.clearValueCount=2;pass.pClearValues=clears.data();
  vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
  // A frame with a Material on particles draws with the Material variant (shader-graph.md SG-005).
  const bool materials=slot->state && slot->state->frame && particles3d::particle_materials(*slot->state->frame);
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,materials && cache.material_pipeline?cache.material_pipeline:cache.pipeline);
  VkViewport viewport{0,0,float(w),float(h),0,1};VkRect2D scissor{{0,0},{w,h}};
  vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
  vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,cache.layout,0,1,&slot->set,0,nullptr);
  vkCmdPushConstants(command,cache.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(p),&p);
  vkCmdDrawIndirect(command,slot->live->buffer,0,1,sizeof(VkDrawIndirectCommand));
  vkCmdEndRenderPass(command);
  }
  if(slot->timing)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,slot->timing,2);
  slot->render_timed=true;
  if(vkEndCommandBuffer(command)!=VK_SUCCESS) return false;
  VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;submit.commandBufferCount=1;submit.pCommandBuffers=&command;
  if(vkQueueSubmit(gpu->queue,1,&submit,slot->fence)!=VK_SUCCESS) return false;
  slot->pending=true;splat_upload.submitted=true;cache.rendered(*slot);if(!splats && !frame.cache)cache.remember(slot->state);
  if(adopted){slot->staged=0;slot->replay_held=false;}
  GrBackendTextures::SetVkImageLayout(&texture,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  GrBackendTextures::SetVkImageLayout(&coverage_texture,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  const auto image=admitted_snapshot(context,slot->output,texture,slot->image_reservation);
  const auto coverage=admitted_snapshot(context,slot->coverage,coverage_texture,slot->image_reservation);
  if(!image || !coverage)return false;
  sk_sp<SkImage> behind_image,behind_coverage;
  if(split) {
    for(auto* written:{&behind_texture,&behind_coverage_texture,&depth_texture})
      GrBackendTextures::SetVkImageLayout(written,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    behind_image=admitted_snapshot(context,slot->behind_output,behind_texture,slot->image_reservation);
    behind_coverage=admitted_snapshot(context,slot->behind_coverage,behind_coverage_texture,slot->image_reservation);
    if(!behind_image || !behind_coverage)return false;
  }
  if(tile) {
    slot->replay_held=true;retained.rendering=slot;retained.rendering_frame=source;retained.rendering_threshold=threshold;retained.rendering_points=points;retained.rendering_samples=samples;
    retained.rendering_image=image;retained.rendering_coverage=coverage;
    retained.rendering_behind_image=behind_image;retained.rendering_behind_coverage=behind_coverage;
    retained.rendering_depth_key=split?depth_key:0;
  } else {
    retained.rendered_threshold=threshold;retained.rendered_points=points;retained.rendered_samples=samples;retained.rendered_path=cache.render_path;retained.frame=source;retained.image=image;retained.coverage=coverage;
    retained.behind_image.reset();retained.behind_coverage.reset();retained.rendered_depth_key=depth_key;
    retained.completed=slot->state;retained.replay.reset();retained.replay_active=false;
  }
  if(progressive && !splats) {
    retained.counts.push_back({slot->count_snapshot,source,image_cache.presented});
    // Match the existing bounded in-flight slot ring; UI age never pins a GPU slot.
    while(retained.counts.size()>8)retained.counts.pop_front();
    ++image_cache.copies;
  }
  if(tile) {
    const auto result=finish_render();if(result<0)return false;if(!result)return provisional(__LINE__);
    // Trails needed more pairs than planned: draw once more with the reported demand.
    if(result==2) {
      static thread_local bool again=false;if(again)return false;
      again=true;const bool drawn=draw_or_stage(canvas,source,metrics,final_quality,surface,shadows,nullptr);again=false;return drawn;
    }
  }
  trace("new-render");
  return complete(image,coverage,behind_image,behind_coverage);
}
} // namespace

bool draw_particles_3d(SkCanvas& canvas, const std::shared_ptr<const core::Particle3DFrame>& input, SceneDrawMetrics& metrics,
    bool final_quality, const ParticleSurfaceDepth* surface, const ParticleShadows* shadows) {
  return draw_or_stage(canvas,input,metrics,final_quality,surface,shadows,nullptr);
}

bool detail::stage_particles_3d(const std::shared_ptr<const core::Particle3DFrame>& input, SceneDrawMetrics& metrics,
    bool final_quality, ParticleStaging& staging) {
  staging={};
  // Never drawn into (draw_or_stage skips every draw while staging).
  SkBitmap pixel;pixel.allocN32Pixels(1,1);
  SkCanvas canvas(pixel);
  return draw_or_stage(canvas,input,metrics,final_quality,nullptr,nullptr,&staging) && staging.slot;
}

std::uint32_t detail::particle_preview_threshold() {
  return detail::progressive_draw_active()?particle_images().viewport.threshold():ParticleViewport{}.threshold();
}
} // namespace vecto::renderer
