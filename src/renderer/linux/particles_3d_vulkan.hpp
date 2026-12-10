#pragma once
#include "linux_vulkan_devices.hpp"
#include "particles_3d_kernels_spirv.hpp"
#include "particles_3d_material_pipeline.hpp"
#include "particles_3d_state.hpp"
#include "particles_3d_surfaces.hpp"
#include "particles_3d_texels.hpp"
#include "include/core/SkRefCnt.h"
#include <array>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::renderer {
struct ParticleSolidCasters;
}
class GrDirectContext;
class SkSurface;
namespace vecto::renderer::particles3d {
struct TileScratch;
struct TilePlan;
class TileRenderer;
class SpriteAtlases;
struct SpriteAtlas;
enum class RenderPath { tiled, sorted_quads };
// Safe even for request-local survivor states: unmatched births never replay old ticks.
bool bounded_continuation(const core::Particle3DFrame&,const State&);
bool compatible_count_history(const core::Particle3DFrame&,const core::Particle3DFrame&);
// Gaussian Splat colour (gaussian-splats.md 5.4): whether the capture is sRGB-encoded, and
// whether each splat is linearised before blending (Scene Linear) instead of the blended
// body converting once (Capture).
[[nodiscard]] bool splat_blends_linearised(const core::GaussianSplatIntent&, const core::GaussianSplatSource&) noexcept;
struct Push final {
  std::array<float,4> x{}, y{}, w{}, depth{}, emission{};
  std::array<std::uint32_t,4> ids{};
  std::array<float,4> clip{};
  std::array<float,4> look{};
};
static_assert(sizeof(Push)==128);
// The render-only records after `window` tick records (projections, Depth Fog, looks, Trail
// sections); returns the Trail recording section's offset, 0 when `staging` bytes cannot hold them.
[[nodiscard]] std::uint32_t append_render_records(const core::Particle3DFrame&,std::vector<std::uint32_t>& table,
    std::size_t table_begin,std::size_t window,std::size_t staging);
// A disk cache record (particles-3d.md 7.7) uploaded for drawing: device-local state rows and
// their one staging copy, filled on a worker.
struct CacheRecord final {
  std::shared_ptr<State> state;
  std::unique_ptr<Buffer> staging;
  VkDeviceSize state_bytes{}, trail_bytes{};
  std::string diagnostic;
  bool ok{};
};
struct ObjectReadback; // particles_3d_objects.hpp
struct CounterSnapshot final {
  std::optional<std::uint32_t> count;
  bool capacity_exhausted{};
  bool failed{};
};
struct FrameTiming final { double simulation_ms{}, render_ms{}, blocking_wait_ms{}; std::uint32_t simulated_ticks{}, blocking_waits{}; };
// The behind slab's targets and the surface depth (packed linear camera depth bits, resampled to
// the particle image) of a split plan; both colour targets are written in full.
struct SplitTargets final {VkImage emission{},coverage{};VkImageView depth{};};
struct Slot final {
  VkFence fence{};
  VkQueryPool timing{};
  bool render_timed{};
  double blocking_wait_ms{};
  std::uint32_t blocking_waits{};
  std::uint32_t simulated_ticks{};
  std::uint32_t table_ticks{}; // Ticks in this submission's rebased force table.
  VkCommandBuffer command{};
  VkImageView view{}, coverage_view{};
  VkFramebuffer framebuffer{};
  // Depth merge with a 3D Layer's surfaces (particles-3d-gltf.md 4.1): the slab behind the
  // nearest surface, and the surface depth resampled to the particle image it was split by.
  VkImageView behind_view{}, behind_coverage_view{}, depth_view{};
  VkFramebuffer behind_framebuffer{};
  bool pending{};
  bool replay_held{};
  VkDescriptorPool descriptors{};
  VkDescriptorSet set{};
  std::shared_ptr<State> state, previous;
  std::unique_ptr<Buffer> forces, scratch, grid, live, counter, birth_inputs, free_slots, sort;
  std::unique_ptr<Buffer> events; // Shape Particles event records (events.comp); none without them.
  // Inherit Color textures this submission samples, and the upload it records when they are new.
  std::shared_ptr<const TexelPool> texels;
  std::unique_ptr<Buffer> texel_staging;
  // Avoid distance grids this submission reads, and the upload it records when they are new.
  std::shared_ptr<const SurfacePool> surfaces;
  std::unique_ptr<Buffer> surface_staging;
  // Emit From Splats (gaussian-splats.md 8): the capture's static records the births read, and
  // their first upload, kept alive by the slot until its submission completes.
  std::shared_ptr<State> splat_capture;
  std::unique_ptr<Buffer> splat_staging;
  // A Gaussian Splat shadow grid this submission copies from or into (gaussian-splats.md 7).
  std::shared_ptr<Buffer> shadow_grid;
  // The 3D Layer's particle shadow grid this submission reads (particles-3d.md 8.6), kept alive
  // until its fence.
  std::shared_ptr<Buffer> particle_shadows;
  // Particle shadows (particles-3d.md 8.6): the token of the 3D Layer shadow pass whose system
  // simulation this slot holds (0: none), submitted ahead of the system's draw, which then
  // records its render into `second_command` (swapped into `command`). The descriptor sets a
  // slot building the layer's grid binds per caster.
  std::uint64_t staged{};
  VkCommandBuffer second_command{};
  VkDescriptorPool particle_shadow_descriptors{};
  // Building a 3D Layer's grid (GS-007): one descriptor set per caster, their tables and the
  // first uploads of other captures' records (with their sources, discarded unless submitted),
  // and those records, kept alive until the submission completes.
  VkDescriptorPool shadow_descriptors{};
  std::vector<std::unique_ptr<Buffer>> shadow_buffers;
  std::vector<std::shared_ptr<State>> shadow_states;
  std::vector<const core::GaussianSplatSource*> shadow_uploads;
  // The 3D Layer's solid shadow layer this submission builds or copies (particles-3d.md 8.6,
  // P3D-006 C): its meshes' upload, instances and layer, kept alive until its fence, and the
  // descriptor set its build binds.
  std::vector<std::shared_ptr<Buffer>> solid_shadow_inputs;
  VkDescriptorPool solid_shadow_descriptors{};
  std::shared_ptr<CounterSnapshot> count_snapshot;
  sk_sp<SkSurface> output, coverage, behind_output, behind_coverage, depth;
  std::shared_ptr<solid::RenderBudget::Reservation> image_reservation;
  std::unique_ptr<TileScratch> tiles;
  // Sprite atlas this submission reads and the surfaces its upload copies from.
  std::shared_ptr<SpriteAtlas> sprite_atlas;
  std::vector<sk_sp<SkSurface>> sprite_surfaces;
  Slot();
  ~Slot();
};
// Any particle cache (canvas or playback cache builder) is compiling its pipelines (prepare()).
[[nodiscard]] bool pipelines_preparing() noexcept;
class Cache final {
public:
  Cache();
  ~Cache();
  bool initialize(VulkanDevices, std::shared_ptr<solid::RenderBudget> budget = {});
  // Interactive first use: compiles every particle pipeline (initialize() and the tile
  // renderer) on a worker, because the driver's shader compile can take seconds the first
  // time after installing or updating Vecto. Without `wait` it returns preparing until the
  // worker finishes; nothing else may use the cache meanwhile (preparing() guards it).
  enum class Readiness { ready, preparing, failed };
  Readiness prepare(VulkanDevices, std::shared_ptr<solid::RenderBudget> budget, bool wait);
  [[nodiscard]] bool preparing() const noexcept {return preparing_.valid();}
  // The Material variants of the particle pipelines (shader-graph.md SG-005), compiled off the
  // drawing thread on the first frame with a Material, like prepare(): minutes without a driver
  // cache entry. Interactive frames keep the last image meanwhile; final output waits (`wait`).
  Readiness prepare_materials(bool wait);
  Slot* acquire();
  // Systems left the scene: drops the history of every other owner and frees idle slots,
  // which otherwise wait for the next acquire(); with no owner left, the pooled buffers too.
  void retain_only(std::span<const std::uint64_t> owners);
  bool simulate(Slot&,const std::shared_ptr<const core::Particle3DFrame>&,
      std::shared_ptr<State> previous = {}, std::uint32_t max_ticks = UINT32_MAX, std::uint32_t preview_threshold = 16777216U);
  void remember(const std::shared_ptr<State>&);
  void evict_history_for(std::size_t bytes);
  bool compact(Slot&,bool counter_snapshot=false);
  void poll_counters();
  bool sort_depth(Slot&,const Push&);
  // Records the frame's Sprite atlas upload (particles_3d_sprites.hpp) into the slot before
  // its tiles; false explains in `diagnostic` why the atlas cannot be built.
  bool prepare_sprites(Slot&,GrDirectContext&,const core::Particle3DFrame&,float raster_scale,std::string& diagnostic);
  bool render_tiles(Slot&,const Push&,const TilePlan&,VkImage,VkImage,const SplitTargets& split={});
  // Gaussian Splat frames (particles_3d_splats.cpp): binds the capture's records as the slot's
  // state, recording their one-time upload into the slot when `uploaded` comes back true,
  // and writes the frame's splat table. A caller that then fails to submit discards it.
  bool prepare_splats(Slot&,const core::Particle3DFrame&,std::string& diagnostic,bool& uploaded);
  // The capture's static records on the GPU, uploaded once per decoded source and shared by
  // its displays and Emit From Splats births; `uploaded` reports a first upload recorded now.
  std::shared_ptr<State> splat_records(Slot&,const std::shared_ptr<const core::GaussianSplatSource>&,
      std::unique_ptr<Buffer>& staging,std::string& diagnostic,bool& uploaded);
  bool prepare_splat_births(Slot&,const core::Particle3DFrame&,std::string& diagnostic,bool& uploaded);
  // Starts staging the capture's records for their one-time upload on a worker (allocating
  // and filling hundreds of MB of pinned memory takes the driver about half a second at 2M
  // splats) and returns at once; true once splat_records() will not wait for it. `wait`
  // blocks until then (output and other non-interactive draws).
  bool splat_records_staged(const std::shared_ptr<const core::GaussianSplatSource>&,bool wait);
  bool record_splat_prepasses(Slot&,const core::Particle3DFrame&,const std::vector<std::uint32_t>& table,std::string& diagnostic);
  bool record_splat_shadow_grid(Slot&,const core::Particle3DFrame&,VkDeviceSize lanes,VkDeviceSize grid,std::string& diagnostic);
  void discard_splats(const core::GaussianSplatSource*);
  // Particle shadows (particles_3d_shadows.cpp, particles-3d.md 8.6): a casting system whose
  // simulation a staged slot holds, the frame it simulated and the time its state reached.
  struct ParticleShadowCaster final {
    Slot* slot{};
    std::shared_ptr<const core::Particle3DFrame> frame;
    double state_seconds{};
  };
  // The 3D Layer's Gaussian Splat grid as particles read it (particle_shadow_grid.glsl's second
  // layer): after prepare_splats() recorded `frame`'s grid into a slot's `live`, its header in
  // grid space and where its columns sit in `live`. False when the capture has no grid.
  bool splat_shadow_layer(const core::Particle3DFrame& frame, std::vector<std::uint32_t>& header, VkDeviceSize& offset,
      VkDeviceSize& bytes) const;
  // Records into `slot` the 3D Layer's particle shadow grid (`header`: particle_shadow_header)
  // from `casters`, whose simulations were submitted before it; `keep` is the share of each
  // caster's particles deposited. With `splat_header`, the splat grid prepare_splats() recorded
  // into the slot's `live` (at `splat_offset`, `splat_bytes` long) is copied in as the second
  // layer; with `solid_header`, the solid layer `solid_layer` (record_solid_shadow_layer) after
  // it. Null, explained in `diagnostic`, when it cannot.
  std::shared_ptr<Buffer> record_particle_shadow_grid(Slot& slot, std::span<const ParticleShadowCaster> casters,
      std::vector<std::uint32_t> header, double keep, const std::vector<std::uint32_t>* splat_header,
      VkDeviceSize splat_offset, VkDeviceSize splat_bytes, const std::vector<std::uint32_t>* solid_header,
      const Buffer* solid_layer, std::string& diagnostic);
  // The last grids built from complete caster sets, by their casters' identity: a still frame or
  // a camera move reuses one instead of simulating and depositing again.
  // Records into `slot` the 3D Layer's solid shadow layer for `casters` under `lights` at
  // `columns` per side (particles_3d_solid_shadows.hpp), or takes the kept one built for equal
  // inputs; `header` receives its header. Null, explained in `diagnostic`, when it cannot.
  std::shared_ptr<Buffer> record_solid_shadow_layer(Slot& slot, const std::shared_ptr<const ParticleSolidCasters>& casters,
      std::span<const core::Layer3DFrameLight> lights, std::uint32_t columns, std::vector<std::uint32_t>& header,
      std::string& diagnostic);
  // Records into `slot` a path-traced region's nearest surface depth for a particle image of
  // `width` x `height` seen by `camera`: `casters` rasterized (solid_depth.comp) and packed into
  // `target` (the split's depth image, now in `layout_before`), left shader-readable. False,
  // explained in `diagnostic`, when it cannot.
  bool record_solid_depth(Slot& slot, const std::shared_ptr<const ParticleSolidCasters>& casters,
      const core::CameraView& camera, std::uint32_t width, std::uint32_t height, VkImage target,
      VkImageLayout layout_before, std::string& diagnostic);
  // The solids' meshes uploaded for `casters` (kept by their geometry), and a descriptor set
  // binding them, an instance table and an output buffer for the solid kernels.
  std::shared_ptr<Buffer> solid_geometry(Slot& slot, const std::shared_ptr<const ParticleSolidCasters>& casters,
      std::string& diagnostic);
  VkDescriptorSet solid_descriptors(Slot& slot, const Buffer& geometry, const Buffer& instances, const Buffer& output,
      VkDeviceSize output_bytes);
  // Records into `slot` the export of `source`'s Object particles (particles_3d_objects.hpp,
  // object_export.comp) into `readback.records`, which holds `readback.capacity` records;
  // `source`'s simulation was submitted before it. False, explained in `diagnostic`, when it
  // cannot.
  bool record_object_export(Slot& slot, const ParticleShadowCaster& source, const ObjectReadback& readback,
      std::string& diagnostic);
  [[nodiscard]] std::shared_ptr<Buffer> kept_particle_shadows(std::uint64_t key) const;
  void keep_particle_shadows(std::uint64_t key, std::shared_ptr<Buffer> grid);
  // Disk cache playback (7.7): starts reading and staging `frame`'s baked record on a worker and
  // returns at once; true once replay_cache() will not wait for it. `wait` blocks until then.
  bool cache_record_staged(const core::Particle3DFrame& frame,bool wait);
  // Records the slot's state from the baked record (its first upload when new) and the render
  // table, in place of simulate(); false explains in `diagnostic`.
  // `uploaded` reports a first upload recorded now: a caller that then fails to submit the slot
  // discards it with discard_cache_record().
  bool replay_cache(Slot&,const std::shared_ptr<const core::Particle3DFrame>&,std::string& diagnostic,bool& uploaded);
  void discard_cache_record(std::uint64_t owner);
  // Internal qualification selector; authored appearance and simulation are unchanged.
  RenderPath render_path{RenderPath::tiled};
  bool qualification_counter_snapshot{}; // Opt-in harness warmup check; production remains asynchronous.
  // Qualification reads only completed queries; never waits or maps particle data.
  [[nodiscard]] std::optional<FrameTiming> completed_timing() const;
  [[nodiscard]] CounterSnapshot completed_counter() const;
  [[nodiscard]] std::size_t peak_bytes() const;
  [[nodiscard]] std::size_t checkpoint_count() const;
  // Recycles this cache's released buffers (see BufferPool).
  [[nodiscard]] const std::shared_ptr<BufferPool>& pool() const noexcept { return pool_; }
  void rendered(Slot& slot);
  [[nodiscard]] std::size_t available_image_bytes() const;
  [[nodiscard]] std::size_t available_staging_bytes() const;
  // Additional device/staging payload, excluding an already resident DoF table.
  [[nodiscard]] std::array<std::size_t,2> tile_initialization_bytes(const TilePlan&) const;
  bool admit_images(Slot&,std::size_t bytes);
  VulkanDevices gpu{};
  float timestamp_period{};
  std::uint64_t timestamp_mask{UINT64_MAX};
  VkPipeline pipeline{};
  VkPipeline material_pipeline{}; // The instanced-quad pipeline for frames with a Material (SG-005).
  // The Material quad pipeline, created on first use; the plain one when it failed.
  [[nodiscard]] VkPipeline quad_material_pipeline();
  VkPipelineLayout layout{};
  VkRenderPass render_pass{};
  VkCommandPool commands{};
  VkDescriptorSetLayout bindings{};
  VkPipeline compute{}, noise{}, forces{}, compact_pipeline{}, schedule{}, sort_pipeline{}, trails_pipeline{};
  VkPipeline grid_pipeline{}, neighbours_pipeline{}; // Repel and Flock (grid.comp, neighbours.comp).
  VkPipeline avoid_pipeline{}; // Avoid's Trail lookup (avoidgrid.comp).
  VkPipeline surface_bake_pipeline{}; // Posable distance grids (surfacebake.comp).
  VkPipeline fields_pipeline{}; // Field programs (field.comp).
  VkPipeline splat_shadow_pipeline{}; // Gaussian Splat shadow grid (splat_shadow.comp).
  VkPipeline particle_shadow_pipeline{}; // 3D Layer particle shadow grid (particle_shadow.comp).
  // Its Material variant (shader-graph.md SG-005), compiled in the background; reset before `layout`.
  MaterialPipeline particle_shadow_material_pipeline;
  VkPipeline solid_shadow_pipeline{}; // 3D Layer solid shadow layer (solid_shadow.comp).
  VkPipeline solid_depth_pipeline{}; // A traced region's surface depth (solid_depth.comp).
  VkPipeline object_export_pipeline{}; // Object particles for the path tracer (object_export.comp).
  VkPipeline events_pipeline{}; // Shape Particles event records (events.comp).
private:
  Slot* last_render_{}; // Borrowed from slots_; invalidated when that slot is acquired again.
  // Per System: the baked record shown last (uploaded) and the one being staged.
  struct CacheRecords final {
    const void* file{};
    std::uint32_t frame{UINT32_MAX}, staging_frame{UINT32_MAX};
    const void* staging_file{};
    std::shared_ptr<const void> file_hold, staging_hold; // Keep the opened caches alive.
    std::shared_ptr<CacheRecord> ready;
    std::future<CacheRecord> staging;
  };
  std::unordered_map<std::uint64_t,CacheRecords> records_;
  std::unique_ptr<TileRenderer> tiles_;
  // A capture's records staged off the render thread: device-local buffers and the filled
  // host-visible copy the first frame's command buffer copies into them.
  struct StagedSplats final {
    std::shared_ptr<State> state;
    std::unique_ptr<Buffer> staging;
    VkDeviceSize base_bytes{}, extra_bytes{};
    bool allocated{}, ok{};
  };
  static StagedSplats stage_splats(VulkanDevices,std::shared_ptr<solid::RenderBudget>,const core::GaussianSplatSource&);
  struct SplatEntry final {
    std::weak_ptr<const core::GaussianSplatSource> source;
    std::shared_ptr<State> state;
    std::future<StagedSplats> staging;  // Valid while the worker stages the records.
  };
  // 3D Layer shadow grids (gaussian-splats.md 7, GS-007) by the hash of every caster's table
  // words they depend on, newest first (at most kRetainedShadowGrids): a frame whose casters,
  // placements, settings and lights did not change copies one instead of rebuilding it, and
  // the other captures of the layer copy the grid the first one built. `offset` is the grid's
  // first byte in `buffer`.
  struct ShadowGrid final {
    std::uint64_t key{};
    std::shared_ptr<Buffer> buffer;
    VkDeviceSize offset{};
  };
  std::vector<ShadowGrid> shadow_grids_;
  std::vector<std::pair<std::uint64_t, std::shared_ptr<Buffer>>> particle_shadow_grids_;
  // Solid shadow layers by their inputs' identity, newest first, and the meshes of the last
  // caster sets (pinned by their casters, so a mesh address in a key is never reused).
  struct SolidShadowLayer final {
    std::uint64_t key{};
    std::shared_ptr<Buffer> buffer;
    std::vector<std::uint32_t> header;
  };
  std::vector<SolidShadowLayer> solid_shadow_layers_;
  struct SolidGeometry final {
    std::uint64_t key{};
    std::shared_ptr<Buffer> buffer;
    std::shared_ptr<const ParticleSolidCasters> casters;
  };
  std::vector<SolidGeometry> solid_geometries_;  // Newest first.
  // Uploaded captures by decoded source; entries whose source expired are dropped.
  std::unordered_map<const core::GaussianSplatSource*,SplatEntry> splats_;
  void retain_splats();
  std::unique_ptr<SpriteAtlases> sprites_;
  TexelPools texels_;
  SurfacePools surfaces_;
  VkShaderModule module(Kernel) const;
  bool graphics_pipeline(bool material=false);
  bool material_pipeline_attempted_{};
  void release(Slot&);
  // Releases a slot no presentation pins once its GPU work completed.
  bool recycle(Slot&);
  std::vector<std::unique_ptr<Slot>> slots_;
  std::vector<std::shared_ptr<State>> states_;
  std::shared_ptr<solid::RenderBudget> budget_;
  std::shared_ptr<BufferPool> pool_;
  std::future<bool> preparing_; // The worker of prepare(), until its result is taken.
  std::future<bool> material_preparing_; // The worker of prepare_materials().
  bool materials_prepared_{};
};
} // namespace vecto::renderer::particles3d
