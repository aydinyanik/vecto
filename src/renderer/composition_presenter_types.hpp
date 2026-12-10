#pragma once

#include "render_stage_timings.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>
#include <string>

// Platform-neutral presenter telemetry shared by the Windows and Linux presenters.
namespace vecto::core { struct Particle3DFrame; }
namespace vecto::renderer {

struct ParticleReplayProgress {
  std::weak_ptr<const core::Particle3DFrame> request;
  std::uint32_t completed_ticks{}, target_ticks{};
};

struct PresenterMetrics {
  std::uint64_t image_uploads{}, image_upload_bytes{}, image_cache_hits{};
  // The last frame left Paint Layer tiles converting to the zoom's level of
  // detail; the next submission redraws even if the scene is unchanged.
  bool paint_refine_pending{};
  // The last frame's overlay is still solving (a Growth Field preview). The next submission
  // redraws only the overlay: the scene's pixels did not change.
  bool overlay_refine_pending{};
  // Latest completed GPU counts, at least two presentations old; never a fence wait.
  std::uint64_t particle_live_count{}, particle_count_systems{}, particle_counter_copies{};
  bool particle_count_pending{};
  double particle_preview_fraction{1.}; // Full logical count above; viewport may show a stable subset.
  // Current-request simulation progress; published ticks have passed their GPU fence.
  std::vector<ParticleReplayProgress> particle_replay;
  bool particle_capacity_exhausted{};
  std::string particle_render_diagnostic;
  // 3D particle pipelines are compiling on a worker (first use after installing or updating).
  bool particle_pipelines_preparing{};
  std::uint64_t effect_cache_hits{}, effect_cache_misses{}, effect_cache_evictions{};
  std::uint64_t effect_surface_allocations{}, effect_surface_failures{};
  // The last drawn frame's camera lens layers and pieces drawn without their camera's lens
  // (SceneDrawMetrics; the canvas reports the latter once, TRACK-004).
  std::uint64_t camera_lens_layers{}, camera_lens_fallbacks{};
  std::uint64_t material_cache_misses{}, material_sampled_pixels{}, interactive_readbacks{};
  std::size_t effect_cache_bytes{}, material_cache_bytes{}, retained_cache_bytes{};
  std::uint64_t adapter_luid{};
  std::uint64_t device_luid{};
  std::uint64_t hwnd_epoch{};
  std::uint64_t generation{};
  std::uint64_t frames_presented{};
  std::uint64_t presentation_only_frames{};
  std::uint64_t partial_redraw_frames{};  // scene draws clipped to planned damage
  std::uint64_t artwork_tile_renders{};  // cumulative tile (re)draws
  std::uint64_t artwork_tile_reuses{};   // cumulative tiles blitted unchanged
  std::size_t artwork_tile_bytes{};
  std::uint64_t explicit_sample_readbacks{};
  double maximum_sample_readback_ms{}; // Request-to-completion latency, not CPU blocking.
  double maximum_sample_submit_ms{};
  double maximum_sample_poll_ms{};
  std::uint64_t explicit_sample_pixels{};
  std::uint32_t peak_sample_batches{};
  std::uint64_t resize_commits{};
  std::uint64_t gpu_submissions{};
  std::uint64_t fence_signals{};
  std::uint64_t present_attempts{};
  std::uint64_t content_set_attempts{};
  std::uint64_t composition_commit_attempts{};
  std::uint64_t generation_quarantines{};
  std::uint64_t process_lifetime_quarantines{};
  std::uint64_t shutdown_detach_attempts{};
  std::uint64_t shutdown_detach_failures{};
  std::uint64_t shutdown_commit_attempts{};
  std::uint64_t shutdown_commit_failures{};
  std::uint64_t adapters_enumerated{};
  std::uint64_t software_adapters_rejected{};
  std::uint64_t outputs_examined{};
  std::uint64_t scene_items_visited{};
  std::uint64_t instance_records{};
  std::uint64_t instance_batches{};
  std::uint64_t skia_path_resources_created{};
  std::uint64_t skia_path_resources_updated{};
  std::uint64_t text_raster_cache_hits{};
  std::uint64_t text_raster_cache_misses{};
  std::uint64_t text_raster_cache_evictions{};
  std::size_t text_raster_cache_bytes{};
  std::uint64_t scene_draw_calls{};
  double last_renderer_duration_ms{};
  double last_overlay_duration_ms{};
  vecto::renderer::RenderStageTimings last_render_stages{};
  std::uint64_t hwnd_epochs{};
  std::uint32_t active_generations{};
  std::uint32_t staging_generations{};
  std::uint32_t retiring_generations{};
  std::uint32_t peak_active_generations{};
  std::uint32_t peak_staging_generations{};
  std::uint32_t peak_retiring_generations{};
  std::uint32_t peak_total_generations{};
  std::uint32_t swap_chain_buffer_count{};
  bool same_adapter{};
  bool rendering_stopped{};
  bool process_gpu_terminal{};
};

inline void aggregate_presenter_metrics(PresenterMetrics& aggregate,
                                        const PresenterMetrics& completed) noexcept {
  if (completed.hwnd_epochs == 0 || completed.hwnd_epoch <= aggregate.hwnd_epoch) {
    return;
  }
  const bool first = aggregate.hwnd_epochs == 0;
  if (first) {
    aggregate.adapter_luid = completed.adapter_luid;
    aggregate.device_luid = completed.device_luid;
    aggregate.same_adapter = completed.same_adapter;
  } else {
    aggregate.same_adapter = aggregate.same_adapter && completed.same_adapter &&
                             aggregate.adapter_luid == completed.adapter_luid &&
                             aggregate.device_luid == completed.device_luid;
  }
  aggregate.hwnd_epoch = std::max(aggregate.hwnd_epoch, completed.hwnd_epoch);
  aggregate.generation += completed.generation;
  aggregate.frames_presented += completed.frames_presented;
  aggregate.presentation_only_frames += completed.presentation_only_frames;
  aggregate.partial_redraw_frames += completed.partial_redraw_frames;
  aggregate.artwork_tile_renders += completed.artwork_tile_renders;
  aggregate.artwork_tile_reuses += completed.artwork_tile_reuses;
  aggregate.artwork_tile_bytes = std::max(aggregate.artwork_tile_bytes, completed.artwork_tile_bytes);
  aggregate.explicit_sample_readbacks += completed.explicit_sample_readbacks;
  aggregate.maximum_sample_readback_ms = std::max(aggregate.maximum_sample_readback_ms, completed.maximum_sample_readback_ms);
  aggregate.maximum_sample_submit_ms = std::max(aggregate.maximum_sample_submit_ms, completed.maximum_sample_submit_ms);
  aggregate.maximum_sample_poll_ms = std::max(aggregate.maximum_sample_poll_ms, completed.maximum_sample_poll_ms);
  aggregate.explicit_sample_pixels += completed.explicit_sample_pixels;
  aggregate.peak_sample_batches = std::max(aggregate.peak_sample_batches, completed.peak_sample_batches);
  aggregate.resize_commits += completed.resize_commits;
  aggregate.gpu_submissions += completed.gpu_submissions;
  aggregate.fence_signals += completed.fence_signals;
  aggregate.present_attempts += completed.present_attempts;
  aggregate.content_set_attempts += completed.content_set_attempts;
  aggregate.composition_commit_attempts += completed.composition_commit_attempts;
  aggregate.generation_quarantines += completed.generation_quarantines;
  aggregate.process_lifetime_quarantines += completed.process_lifetime_quarantines;
  aggregate.shutdown_detach_attempts += completed.shutdown_detach_attempts;
  aggregate.shutdown_detach_failures += completed.shutdown_detach_failures;
  aggregate.shutdown_commit_attempts += completed.shutdown_commit_attempts;
  aggregate.shutdown_commit_failures += completed.shutdown_commit_failures;
  aggregate.adapters_enumerated += completed.adapters_enumerated;
  aggregate.software_adapters_rejected += completed.software_adapters_rejected;
  aggregate.outputs_examined += completed.outputs_examined;
  aggregate.scene_items_visited += completed.scene_items_visited;
  aggregate.instance_records += completed.instance_records;
  aggregate.instance_batches += completed.instance_batches;
  aggregate.skia_path_resources_created += completed.skia_path_resources_created;
  aggregate.skia_path_resources_updated += completed.skia_path_resources_updated;
  aggregate.text_raster_cache_hits += completed.text_raster_cache_hits;
  aggregate.text_raster_cache_misses += completed.text_raster_cache_misses;
  aggregate.text_raster_cache_evictions += completed.text_raster_cache_evictions;
  aggregate.text_raster_cache_bytes = completed.text_raster_cache_bytes;
  aggregate.scene_draw_calls += completed.scene_draw_calls;
  aggregate.image_uploads += completed.image_uploads;
  aggregate.image_upload_bytes += completed.image_upload_bytes;
  aggregate.image_cache_hits += completed.image_cache_hits;
  aggregate.effect_cache_hits += completed.effect_cache_hits;
  aggregate.effect_cache_misses += completed.effect_cache_misses;
  aggregate.effect_cache_evictions += completed.effect_cache_evictions;
  aggregate.effect_surface_allocations += completed.effect_surface_allocations;
  aggregate.effect_surface_failures += completed.effect_surface_failures;
  aggregate.camera_lens_layers = completed.camera_lens_layers;
  aggregate.camera_lens_fallbacks = completed.camera_lens_fallbacks;
  aggregate.material_cache_misses += completed.material_cache_misses;
  aggregate.material_sampled_pixels += completed.material_sampled_pixels;
  aggregate.interactive_readbacks += completed.interactive_readbacks;
  aggregate.effect_cache_bytes = completed.effect_cache_bytes;
  aggregate.material_cache_bytes = completed.material_cache_bytes;
  aggregate.retained_cache_bytes = completed.retained_cache_bytes;
  aggregate.last_renderer_duration_ms = completed.last_renderer_duration_ms;
  aggregate.last_overlay_duration_ms = completed.last_overlay_duration_ms;
  aggregate.last_render_stages = completed.last_render_stages;
  aggregate.hwnd_epochs += completed.hwnd_epochs;
  aggregate.active_generations += completed.active_generations;
  aggregate.staging_generations += completed.staging_generations;
  aggregate.retiring_generations += completed.retiring_generations;
  aggregate.peak_active_generations =
      std::max(aggregate.peak_active_generations, completed.peak_active_generations);
  aggregate.peak_staging_generations =
      std::max(aggregate.peak_staging_generations, completed.peak_staging_generations);
  aggregate.peak_retiring_generations =
      std::max(aggregate.peak_retiring_generations, completed.peak_retiring_generations);
  aggregate.peak_total_generations =
      std::max(aggregate.peak_total_generations, completed.peak_total_generations);
  aggregate.swap_chain_buffer_count =
      std::max(aggregate.swap_chain_buffer_count, completed.swap_chain_buffer_count);
  aggregate.rendering_stopped = aggregate.rendering_stopped || completed.rendering_stopped;
  aggregate.process_gpu_terminal =
      aggregate.process_gpu_terminal || completed.process_gpu_terminal;
}

struct DiagnosticGpuFrame final {
  std::uint32_t width{};
  std::uint32_t height{};
  std::uint64_t hash{};
  std::vector<std::uint8_t> bgra_pixels;
};

// Explicit telemetry only: no pixel readback or GPU fence wait.
struct PresenterResources final {
  std::size_t skia_cache_bytes{}, skia_cache_limit{}, skia_purgeable_bytes{};
  // Textures the app owns outside Ganesh's budget on this context (working surface, resident uploads,
  // cached frames): bounded by their own caches, not by skia_cache_limit.
  std::size_t app_texture_bytes{};
  int skia_resources{};
  std::uint64_t local_video_bytes{}, shared_video_bytes{}, local_video_budget{};
  // The highest local usage over the last one to two seconds, including allocation
  // bursts between driver readings (0: not tracked, use local_video_bytes).
  std::uint64_t local_video_peak_bytes{};
  bool video_memory_available{}, video_memory_shared{};
};

}  // namespace vecto::renderer
