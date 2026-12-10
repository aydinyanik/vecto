#pragma once
#include "scene.hpp"
#include "ray_query.hpp"
#include "adaptive_sampling.hpp"
#include "display.hpp"
#include "ray_camera.hpp"
#include "primary_contribution.hpp"
#include <optix.h>
namespace vecto::solid {
struct FilmPath;
enum class KernelPass : std::uint32_t { trace, prepare_denoise, store_receiver_denoised, display_denoised,
  store_primary_positive, replay_primary };
struct LaunchParams {
  OptixTraversableHandle traversable;
  const MeshView* meshes;
  const Instance* instances;
  const Material* materials;
  const AreaLight* lights;
  unsigned light_count;
  Vec3 environment_low, environment_high;
  const EnvironmentView* environments;
  unsigned environment_count;
  const TextureView* textures;
  // Material graph programs (Scene::shader_words / shader_pool).
  const std::uint32_t* shader_words;
  const float* shader_pool;
  const SurfaceMap* shader_maps;
  // Scene::particles (SG-006), read through Instance::particle.
  const core::shader::field::FieldParticle* particles;
  bool opaque_shadows;
  BounceLimits bounces;
  core::RenderingSpace rendering_space;
  color::RgbMatrix to_rec709;
  color::RgbMatrix from_rec709;
  RayCamera camera;
  Pixel* film;
  ReceiverLighting* receiver; // catcher films only
  unsigned* sample_counts;
  AdaptiveMoments* moments;
  AdaptiveSampling sampling;
  DenoiserGuide* guide_film;
  DenoiserGuide* guides;
  Pixel* denoiser_input;
  Pixel* denoised;
  ReceiverEstimate* denoised_receiver; // catcher films only: filtered estimates (per-sample averages)
  DisplayPixel* display;
  unsigned width, height, sample;
  KernelPass pass;
  PreviewOutput output;
  unsigned denoise_layer; // 0 foreground/beauty, 1 receiver baseline, 2 with objects
  unsigned resolution_divisor;
  // Double-buffered path state at query-queue positions, stored as 16-byte chunks
  // interleaved across positions so a warp moves whole paths with coalesced access.
  void* paths;
  RayQuery* queries;
  // Traversal writes each query's hit and queue position to a shading slot
  // (shade_slot); a primary walk that ended has a slot past path_count and no hit.
  Hit* hits;
  unsigned* shade_order;
  unsigned* active_pixels; // compact list of pixels still above the noise threshold
  // Next active pixel; shading-queue counts for parity 0/1; active pixel count;
  // visibility-queue counts for parity 0/1; primary retries; then per parity the
  // shading slots claimed by misses, by hits and by ended primary walks.
  unsigned* counters;
  unsigned path_count;
  bool primary{};
  // A primary batch traces primary_samples samples of each of the primary_pixels
  // entries of active_pixels: item i is sample i/primary_pixels of pixel entry
  // i%primary_pixels. A pass traces primary_count items (primary_items, or 0.. when
  // null) through path_count queue slots, each owning primary_capacity arena records;
  // slot_items names each slot's item. A path that overflows its records appends its
  // item to retry_items for a narrower pass. Several samples resolve into `resolved`
  // per item and commit in sample order after the batch.
  unsigned primary_region{}, primary_prefix{~0u}, primary_count{}, primary_capacity{};
  unsigned primary_pixels{}, primary_samples{1};
  unsigned* primary_items{};
  unsigned* retry_items{};
  unsigned* slot_items{};
  ResolvedPrimarySample* resolved{};
  unsigned receiver_backdrop{~0u};
  std::uint64_t prefix_revision{};
  core::BlendModeSpace blend_space{core::BlendModeSpace::perceptual};
  PrimaryContribution* contributions{};
  PrimaryReceiverContribution* primary_receivers{};
  Pixel* artwork_film{};
  Pixel* positive_residual{};
  PrimaryContribution* replay_records{};
  PrimaryReceiverContribution* replay_receivers{};
  unsigned* replay_counts{};
  unsigned replay_capacity{};
};
inline constexpr unsigned queue_counter_count=13;
#if defined(__CUDACC__)
// One allocation per participating warp, rather than a contended atomic per ray.
// The hardware lane id, not threadIdx: OptiX programs do not run in CUDA thread blocks.
__device__ __forceinline__ unsigned claim_queue(unsigned* counter) {
  const auto mask=__activemask();
  unsigned lane;
  asm("mov.u32 %0, %%laneid;" : "=r"(lane));
  const auto leader=static_cast<unsigned>(__ffs(mask)-1);
  unsigned base{};
  if (lane==leader) base=atomicAdd(counter,static_cast<unsigned>(__popc(mask)));
  base=__shfl_sync(mask,base,static_cast<int>(leader));
  return base+static_cast<unsigned>(__popc(mask&((1u<<lane)-1u)));
}
// Each parity's query array is partitioned: queries that resume at a surface hit
// fill it from the front, visibility-only queries (shadow, AO, coverage) from the
// back. Launch index -> array position keeps warps on one kind of work, so heavy
// OpenPBR shading never runs with most lanes idle behind visibility resolution.
__device__ __forceinline__ unsigned queue_position(const LaunchParams& p,unsigned parity,unsigned index) {
  const auto shading=p.counters[1+parity];
  if (index<shading) return parity*p.path_count+index;
  if (index-shading<p.counters[4+parity]) return parity*p.path_count+p.path_count-1-(index-shading);
  return ~0u;
}
// Shading slot of launch index `index`, whose query found `hit`. Hits and misses
// diverge most in shading cost (OpenPBR lobes and light sampling vs. ending a path or
// sampling the environment), so they shade in separate warps: misses from the front
// of the shading slots, hits from the back. A primary walk that ended needs no
// shading; it is listed past path_count for solid_finish, leaving a gap between them.
// Visibility queries keep their slots. Warp-aggregated claims keep each traversal
// warp's paths adjacent.
__device__ __forceinline__ unsigned shade_slot(const LaunchParams& p,unsigned parity,unsigned index,
    const RayQuery& query,const Hit& hit) {
  const auto shading=p.counters[1+parity];
  if (index>=shading) return index;
  auto* claims=p.counters+7+3*parity;
  if (p.primary && query.primary_slot!=~0u && primary_walk_ends(query,hit)) return p.path_count+claim_queue(claims+2);
  if (hit.triangle==~0u) return claim_queue(claims);
  return shading-1-claim_queue(claims+1);
}
#endif
struct RaygenData {
  const LaunchParams* parameters;
  unsigned incoming;
};
}
