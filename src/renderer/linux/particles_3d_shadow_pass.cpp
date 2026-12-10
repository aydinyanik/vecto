#include "particles_3d_shadow_pass.hpp"
#include "particles_3d_materials.hpp"

#include "particles_3d_shadows.hpp"
#include "../particles_3d_solid_casters.hpp"
#include "../skia_render_caches.hpp"
#include "../skia_scene_draw_internal.hpp"
#include "vecto/core/particles_3d_frame.hpp"

#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <list>
#include <string>

namespace vecto::renderer {
namespace {

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) {
  return (hash ^ value) * 1099511628211ULL;
}

}  // namespace

ParticleShadows::~ParticleShadows() {
  for (const auto& entry : staged) {
    auto* slot = entry.slot;
    if (!slot || slot->staged != entry.token) continue;
    // No draw rendered it (its image was cached, or the draw failed): the slot recycles after
    // its simulation, which stays a history checkpoint for the next frame.
    if (vkQueueSubmit(queue, 0, nullptr, slot->fence) == VK_SUCCESS) {
      slot->pending = true;
    } else {
      (void)vkQueueWaitIdle(queue);
    }
    slot->staged = 0;
    slot->replay_held = false;
    if (!entry.cached && cache) {
      try {
        cache->remember(slot->state);
      } catch (...) {
        // History is optional; every staged slot must still retire.
      }
    }
  }
}

particles3d::Slot* ParticleShadows::take(std::uint64_t owner, const core::Particle3DFrame* input,
                                         std::uint32_t threshold) const {
  for (auto& entry : staged) {
    if (entry.taken || entry.owner != owner || entry.input != input || entry.threshold != threshold) continue;
    if (!entry.slot || entry.slot->staged != entry.token) continue;
    entry.taken = true;
    return entry.slot;
  }
  return nullptr;
}

std::uint64_t detail::next_shadow_token() noexcept {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<const core::Particle3DFrame> detail::with_shadow_key(
    const std::shared_ptr<const core::Particle3DFrame>& frame, std::uint64_t key) {
  if (!frame || frame->shadow_key == key) return frame;
  // The draw recognises a repeated request by its frame object, so one frame and key always
  // resolve to the same copy while both live (draws run on the canvas thread).
  struct Keyed final {
    std::weak_ptr<const core::Particle3DFrame> source;
    std::shared_ptr<const core::Particle3DFrame> frame;
  };
  thread_local std::list<Keyed> keyed;
  std::erase_if(keyed, [](const Keyed& entry) { return entry.source.expired(); });
  for (const auto& entry : keyed)
    if (entry.source.lock() == frame && entry.frame->shadow_key == key) return entry.frame;
  auto copy = std::make_shared<core::Particle3DFrame>(*frame);
  copy->shadow_key = key;
  keyed.push_front({frame, copy});
  if (keyed.size() > 64) keyed.pop_back();
  return copy;
}

std::shared_ptr<const core::Particle3DFrame> detail::with_shadow_surfaces(
    const std::shared_ptr<const core::Particle3DFrame>& frame) {
  if (!frame || frame->shadow_surfaces) return frame;
  struct Marked final {
    std::weak_ptr<const core::Particle3DFrame> source;
    std::shared_ptr<const core::Particle3DFrame> frame;
  };
  thread_local std::list<Marked> marked;
  std::erase_if(marked, [](const Marked& entry) { return entry.source.expired(); });
  for (const auto& entry : marked)
    if (entry.source.lock() == frame) return entry.frame;
  auto copy = std::make_shared<core::Particle3DFrame>(*frame);
  copy->shadow_surfaces = true;
  marked.push_front({frame, copy});
  if (marked.size() > 64) marked.pop_back();
  return copy;
}

std::shared_ptr<ParticleShadows> prepare_particle_shadows(
    std::span<const std::shared_ptr<const core::Particle3DFrame>> frames, SceneDrawMetrics& metrics,
    bool final_quality, bool surfaces, const std::shared_ptr<const ParticleSolidCasters>& solids) {
  using namespace particles3d;
  // Particle casters; whether anything reads the particle layer; whether particles read the
  // layer's splat grid, and a casting capture of the layer to build that grid from.
  std::vector<std::shared_ptr<const core::Particle3DFrame>> casters;
  std::shared_ptr<const core::Particle3DFrame> splat_source;
  // The first system reading the grid: its lights frame the solid layer (P3D-006 C).
  std::shared_ptr<const core::Particle3DFrame> solid_reader;
  bool reads = false, particles_read = false;
  for (const auto& frame : frames) {
    if (!frame) continue;
    if (!solid_reader && particle_reads_shadows(*frame)) solid_reader = frame;
    particles_read = particles_read || particle_reads_shadows(*frame);
    reads = reads || particle_reads_shadows(*frame) || splat_reads_particle_shadows(*frame);
    if (particle_casts_shadows(*frame) && casters.size() < kMaximumParticleShadowCasters) casters.push_back(frame);
    if (!splat_source && frame->splats && !frame->splat_casters.empty() && !frame->lights.empty())
      splat_source = frame;
  }
  // The layer's Shadow Catchers and meshes (8.6): a casting capture darkens them with both
  // layers (splat.glsl); otherwise the first caster with particles does with the particle layer.
  std::shared_ptr<const core::Particle3DFrame> darkening;
  if (surfaces && !splat_source)
    for (const auto& caster : casters)
      if (!caster->runs.empty() || caster->cache) {
        darkening = caster;
        break;
      }
  reads = reads || darkening;
  const bool particle_layer = !casters.empty() && reads;
  const bool splat_layer = particles_read && splat_source;
  // Solids cast onto lit particles only: catchers and meshes are shadowed by their own renderer.
  const bool solid_layer = solids && solid_reader;
  if (!particle_layer && !splat_layer && !solid_layer) return nullptr;
  auto* context = GrAsDirectContext(detail::render_context());
  if (!context) return nullptr;
  const auto gpu = find_vulkan_devices(*context);
  if (!gpu || !gpu->queue) return nullptr;
  auto& cache = detail::render_caches().get<Cache>();
  const bool progressive = detail::progressive_draw_active();
  const auto readiness = cache.prepare(*gpu, detail::render_caches().render_budget(gpu->render_budget), !progressive);
  if (readiness != Cache::Readiness::ready) return nullptr;
  if (!particle_layer) casters.clear();

  auto result = std::make_shared<ParticleShadows>();
  result->cache = &cache;
  result->queue = gpu->queue;
  if (particle_layer && darkening) result->surfaces = darkening->owner.handle();
  // The grid's identity: every caster's inputs (never the camera), the layer's lights and
  // Shadow Quality, and whether all particles deposit (final output) or a subset.
  const auto& reference = !casters.empty() ? *casters.front() : splat_layer ? *splat_source : *solid_reader;
  std::uint64_t key = 14695981039346656037ULL;
  key = mix(key, final_quality ? 1 : 2);
  key = mix(key, reference.shadow_columns);
  for (const auto& caster : casters) key = mix(key, particle_shadow_cast_key(*caster));
  // A caster with a Material casts with the look's opacity until the Material pipelines are
  // compiled (shader-graph.md SG-005); the grid recasts once they are.
  if (std::ranges::any_of(casters, [](const auto& caster) { return particles3d::particle_materials(*caster); }))
    key = mix(key, cache.prepare_materials(final_quality) == Cache::Readiness::ready ? 3 : 4);
  if (splat_layer) {
    // The splat layer: the casting captures, as placed, with their settings (their frames).
    for (const auto& caster : splat_source->splat_casters) {
      key = mix(key, caster.owner.handle());
      key = mix(key, std::uint64_t(reinterpret_cast<std::uintptr_t>(caster.splats.get())));
      for (const double value : caster.output_from_local.m) key = mix(key, std::bit_cast<std::uint64_t>(value));
    }
    for (const auto& light : splat_source->lights)
      for (const double value : light.world_from_local.m) key = mix(key, std::bit_cast<std::uint64_t>(value));
  }
  if (solid_layer) {
    // The solid layer: the solids as placed, under the reading system's lights.
    key = mix(key, solids->key);
    for (const auto& light : solid_reader->lights) {
      for (const double value : light.world_from_local.m) key = mix(key, std::bit_cast<std::uint64_t>(value));
      key = mix(key, std::bit_cast<std::uint64_t>(light.width));
      key = mix(key, std::bit_cast<std::uint64_t>(light.height));
      key = mix(key, std::bit_cast<std::uint64_t>(light.spread));
    }
  }
  if (const auto kept = cache.kept_particle_shadows(key)) {
    result->grid = kept;
    result->key = key;
    return result;
  }

  std::vector<Cache::ParticleShadowCaster> staged;
  bool complete = true;
  double slots = 0;
  for (const auto& caster : casters) {
    detail::ParticleStaging staging;
    // The darkening system simulates as its draw will draw it: marked (8.6).
    const bool marked = result->surfaces && caster == darkening;
    if (!detail::stage_particles_3d(marked ? detail::with_shadow_surfaces(caster) : caster, metrics, final_quality,
                                    staging)) {
      complete = complete && staging.empty;
      continue;
    }
    result->staged.push_back(
        {caster->owner.handle(), caster.get(), staging.threshold, staging.slot, staging.token, false, bool(caster->cache)});
    staged.push_back({staging.slot, staging.source, staging.state_seconds});
    slots += staging.slot->state->count;
  }
  // The splat layer's records are staged on a worker first, as the capture's own draw waits.
  bool splats_ready = splat_layer && cache.splat_records_staged(splat_source->splats->source, !progressive);
  if (splats_ready)
    for (const auto& caster : splat_source->splat_casters)
      if (caster.splats && !cache.splat_records_staged(caster.splats->source, !progressive)) splats_ready = false;
  if (splat_layer && !splats_ready) complete = false;
  if (staged.empty() && !splats_ready && !solid_layer) return result;
  auto* slot = cache.acquire();
  if (!slot) return result;
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkBeginCommandBuffer(slot->command, &begin) != VK_SUCCESS) return result;
  std::string diagnostic;
  // The splat grid, as the capture's draw records it (or copies the one it keeps), into `live`.
  std::vector<std::uint32_t> splat_header;
  VkDeviceSize splat_offset = 0, splat_bytes = 0;
  bool uploaded = false, splat_copied = false;
  if (splats_ready && cache.prepare_splats(*slot, *splat_source, diagnostic, uploaded))
    splat_copied = cache.splat_shadow_layer(*splat_source, splat_header, splat_offset, splat_bytes);
  if (splat_layer && !splat_copied) complete = false;
  std::vector<std::uint32_t> solid_header;
  std::shared_ptr<Buffer> solid_buffer;
  if (solid_layer)
    solid_buffer = cache.record_solid_shadow_layer(*slot, solids, solid_reader->lights, reference.shadow_columns,
                                                   solid_header, diagnostic);
  // Interactive: a fixed subset of at most kInteractiveShadowParticles slots (decision D19).
  const double keep = final_quality || slots <= kInteractiveShadowParticles ? 1.0 : kInteractiveShadowParticles / slots;
  // A grid that does not fit the budget falls back to fewer columns, down to Standard.
  std::shared_ptr<Buffer> built;
  for (auto columns = reference.shadow_columns; !built && columns >= 128; columns /= 2) {
    auto header = particle_shadow_header(reference.lights, columns);
    if (staged.empty()) header[0] = 0;  // No particle layer: no columns for it.
    built = cache.record_particle_shadow_grid(*slot, staged, std::move(header), keep,
                                              splat_copied ? &splat_header : nullptr, splat_offset, splat_bytes,
                                              solid_buffer ? &solid_header : nullptr, solid_buffer.get(), diagnostic);
  }
  const bool ended = vkEndCommandBuffer(slot->command) == VK_SUCCESS;
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.commandBufferCount = ended ? 1 : 0;
  submit.pCommandBuffers = &slot->command;
  if (vkQueueSubmit(gpu->queue, 1, &submit, slot->fence) != VK_SUCCESS) {
    // The capture uploads recorded here never ran.
    if (uploaded) cache.discard_splats(splat_source->splats->source.get());
    for (const auto* other : slot->shadow_uploads) cache.discard_splats(other);
    return result;
  }
  slot->pending = true;
  if (!built || !ended) return result;
  result->grid = std::move(built);
  // A grid missing a caster still catching up is never reused, nor an image drawn under it.
  if (complete) {
    result->key = key;
    cache.keep_particle_shadows(key, result->grid);
  } else {
    result->key = mix(key, detail::next_shadow_token());
    metrics.paint_refine_pending = true;
  }
  return result;
}

}  // namespace vecto::renderer
