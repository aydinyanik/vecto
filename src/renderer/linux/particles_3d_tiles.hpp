#pragma once
#include "particles_3d_vulkan.hpp"
#include "particles_3d_layers.hpp"
#include "particles_3d_material_pipeline.hpp"
#include <string>
#include <vector>
namespace vecto::renderer::particles3d {
// Interactive motion streaks are limited to this many output pixels, which keeps
// the conservative pair bound independent of particle velocities.
inline constexpr float kMotionStreakLimit=128;
// Matches the authored Output Samples maximum.
inline constexpr std::uint32_t kMaximumOutputSamples=256;
// Conservative allocation plan derived from compact Look metadata, never particle data.
struct TilePlan final {
  std::uint32_t width{},height{},sources{},pairs{},tiles{},chunks{};
  std::uint32_t source_words{22}; // Per-particle projection record; 26 with Cards or Streaks, 34 with Sprites, 2 more when lit, 6 more with Kaleidoscope cuts; last: depth, radius.
  // Motion blur: per-particle streak words (0 when no Look blurs), the exposure in
  // seconds and the shutter open/close World and Local projection rows.
  std::uint32_t motion_offset{};
  float shutter{},shutter_offset{};
  std::array<float,64> shutter_rows{};
  // Final-quality output (8.4/8.5): passes averaged in a float accumulator, each with
  // an aperture point (unit disc x, y) and the centre of its shutter stratum.
  std::uint32_t samples{};
  std::vector<float> sample_table;
  // Aperture bokeh (8.4): the camera iris block (particles_3d_aperture.hpp) after the sample
  // table, empty for Gaussian bokeh. Analytic passes read it (tiles.comp word 53); sampled
  // output instead places its aperture points in the iris.
  std::vector<float> aperture;
  std::array<std::uint32_t,4> offsets{},extra{};
  VkDeviceSize metadata_bytes{},pair_bytes{},partial_bytes{},pixel_bytes{};
  // Connect lines (connect.glsl, particles-3d.md 8.9): the pair search's hash buckets (a power
  // of two, 0 without Connect) and its buffer: four header words, the bucket heads, then per
  // source a list link, its position and membership, and its line slots.
  std::uint32_t connect_buckets{}, connect_objects{};
  VkDeviceSize connect_bytes{4};
  DepthLayers layers;
  // Depth merge with a 3D Layer's surfaces (particles-3d-gltf.md 4.1): every pixel splits its
  // records at the nearest surface depth into a front and a behind slab that share one
  // transmittance (9 partial words instead of 5, and a second packed output image pair).
  bool split{};
  float soft_intersection{}; // Fraction of each particle's radius (tiles.comp word 50).
  // Gaussian Splat mode (splat.glsl): sources are splats, culled, depth-sorted and
  // projected on the GPU before the shared tile stages.
  bool splats{};
  [[nodiscard]] std::uint32_t partial_words() const noexcept {return split?9U:5U;}
  [[nodiscard]] VkDeviceSize bytes() const;
};
// `trail_pairs` adds tile pairs for Trail segments (particles_3d_trails.hpp).
[[nodiscard]] std::optional<TilePlan> tile_plan(const core::Particle3DFrame&,std::uint32_t sources,
    std::uint32_t width,std::uint32_t height,bool points=false,std::uint32_t samples=0,std::uint64_t trail_pairs=0,
    bool split=false);
// A Gaussian Splat frame's plan: `splats` records, at least `pairs` tile pairs (the GPU
// reports the pairs a frame needed; there is no a-priori screen bound for splats).
// Particles drawn with a Splat look (gaussian-splats.md 8) have no a-priori tile bound: like
// trail segments, their pairs are planned from the last reported demand.
[[nodiscard]] bool splat_look_pairs(const core::Particle3DFrame&);
[[nodiscard]] std::optional<TilePlan> splat_tile_plan(const core::Particle3DFrame&,std::uint32_t splats,
    std::uint32_t width,std::uint32_t height,std::uint64_t pairs,std::uint32_t samples=0,bool split=false);
struct TileScratch final {
  Buffer metadata,pairs,partials,pixels,status,connect;
  std::unique_ptr<Buffer> dof_upload;
  VkDevice device{};
  VkDescriptorPool descriptors{};
  VkDescriptorSet set{};
  ~TileScratch();
};
class TileRenderer final {
 public:
  ~TileRenderer();
  bool initialize(VulkanDevices);
  // Writes both colour targets in full; their earlier contents and layouts are discarded.
  bool record(Slot&,const Push&,const TilePlan&,VkImage,VkImage,
      const std::shared_ptr<solid::RenderBudget>&,const std::shared_ptr<BufferPool>& pool={},const SplitTargets& split={});
  void submitted(const Slot&);
  // Compiles the Material variant (Cache::prepare_materials' worker); true when it exists.
  bool prepare_material() {return material_pipeline_.get()!=VK_NULL_HANDLE;}
  // A completed slot's scratch: kept, with its budget reservations, for the next record
  // that fits in it. Steady playback then never reallocates (or has the kernel zero) the
  // pair and partial buffers, which exceed what the idle pool may hold.
  void retain(std::unique_ptr<TileScratch>);
  // Frees the retained scratch (no system left to draw).
  void release_retained() {retained_.reset();}
  [[nodiscard]] std::array<std::size_t,2> initialization_bytes() const;
 private:
  VulkanDevices gpu_{};
  VkPipeline pipeline_{};
  VkPipelineLayout layout_{};
  // Frames with a Material on particles (shader-graph.md SG-005); reset before layout_ is freed.
  MaterialPipeline material_pipeline_;
  VkDescriptorSetLayout bindings_{};
  VkSampler sprite_sampler_{}, depth_sampler_{};
  // Output pass: a fullscreen draw of the composed pixels into both colour targets.
  VkRenderPass output_pass_{};
  VkPipelineLayout output_layout_{};
  VkPipeline output_pipeline_{};
  bool output_pipeline();
  std::unique_ptr<Buffer> dof_table_;
  // A zero shadow header (no lights) for draws that read no particle shadow grid.
  std::unique_ptr<Buffer> no_shadows_;
  std::unique_ptr<TileScratch> retained_;
  bool dof_submitted_{};
};
} // namespace vecto::renderer::particles3d
