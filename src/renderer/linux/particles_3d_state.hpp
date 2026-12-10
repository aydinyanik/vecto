#pragma once
#include "linux_vulkan_devices.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "solid/render/render_budget.hpp"
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace vecto::renderer::particles3d {
// Released buffers of one Cache. Creating and freeing Vulkan memory costs about
// a millisecond per buffer, and every submission needs several. Sizes round up
// to classes at most 12.5% larger (scratch grows a little every frame); a request
// takes the smallest pooled buffer that fits within half again its size. The
// least recently released buffers are freed beyond the byte and count bounds.
// A pooled buffer releases its budget reservation and reserves again on reuse,
// so idle memory never denies other budget users.
// Compute subgroup ballots, which the radix scatters rank with (spec D3).
[[nodiscard]] bool supports_ballots(VulkanDevices);
class BufferPool final {
 public:
  struct Entry final {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkDeviceSize capacity{}, bytes{}; // Buffer size and its memory requirement.
    bool upload{};
  };
  // `limit` caps pooled bytes; pooled memory is outside the render budget.
  BufferPool(VkDevice device, std::size_t limit) : device_(device), limit_(limit) {}
  ~BufferPool();
  BufferPool(const BufferPool&) = delete;
  BufferPool& operator=(const BufferPool&) = delete;
  [[nodiscard]] static VkDeviceSize capacity_for(VkDeviceSize bytes);
  [[nodiscard]] std::optional<Entry> take(VkDeviceSize capacity, bool upload);
  // Keeps the buffer within the pool bounds; otherwise frees it.
  void give(Entry);
  // Owner teardown: frees pooled buffers now and every later return.
  void close();
  // Frees the pooled buffers now; later returns are pooled again.
  void clear();
 private:
  void destroy(const Entry&) const;
  VkDevice device_;
  std::size_t limit_{}, bytes_{};
  std::mutex mutex_;
  std::vector<Entry> entries_;
  bool closed_{};
};
struct Buffer final {
  VkDevice device{};
  VkBuffer buffer{};
  VkDeviceMemory memory{};
  VkDeviceSize size{}, capacity{}; // Used and allocated bytes.
  bool upload{};
  std::shared_ptr<solid::RenderBudget::Reservation> reservation;
  std::shared_ptr<BufferPool> pool;
  ~Buffer();
  // With a pool, released memory returns to it and may come back here with old
  // contents. `zero` (a recording command buffer) clears reused memory before
  // later commands; callers that initialize every used byte pass none.
  bool allocate(VulkanDevices,VkDeviceSize,bool upload,const std::shared_ptr<solid::RenderBudget>&,
      std::shared_ptr<BufferPool> pool={},VkCommandBuffer zero={});
  bool write(const void*,std::size_t);
};
struct State final {
  Buffer channels, batches;
  Buffer trails; // Trail position histories (trail_words), `count` slots per row; empty without Trails.
  std::shared_ptr<const core::Particle3DFrame> frame;
  std::uint32_t count{},tick{},emitted_ticks{};
  std::uint32_t preview_threshold{16777216U}; // Partial trajectories cannot restart full output.
  // A disk cache record (7.7): the time its state was simulated to. Never a history checkpoint.
  double cache_seconds{};
};
struct SimulationPush final {
  std::array<float,4> x{},y{},z{},emission{};
  std::array<std::uint32_t,4> ids{},slots{},ticks{},capacity{};
};
static_assert(sizeof(SimulationPush)==128);
// State channels are scalar SOA: xyz position, xyz velocity, birth, life,
// ID low/high, flags; oriented systems add the orientation quaternion's xyz (w >= 0,
// orient.glsl). Event systems (Shape Particles, 7.6) also reserve those and add the
// inherited color (14: parent population + 1, 15: its life and hue unit as two unorm16)
// the death mark (16: stamp of the step it died in, 17: flags before that) and
// the spawn Condition results (18: one bit per Particles emitter, events.comp).
// No padded vec3 storage and no CPU particle arrays.
// Emit From Splats (gaussian-splats.md 8) adds each particle's inherited covariance and opacity
// in the static splat record's layout (19: log scale x | y halves, 20: log scale z half |
// opacity unorm16 << 16), in the simulation frame; its turn is the orientation channel.
// Grid Flow systems (particles-3d.md 7.4) append five channels after those (gridflow.glsl):
// what is left of the segment, the distance travelled since its last turn, the direction's
// heading and pitch in the operator's frame, and the entered flag, owning operator and
// segment number.
// Avoid systems (7.4) append one channel after those (avoid.glsl): bit 0 marks a detection
// during the last step, the bits above count the particle's detections.
// Form systems (7.4) append four channels after those (form.glsl): the owning Form (bits 0-4,
// its index plus one) and the released mask (bits 8-31, one bit per Form); the capture time
// (Time Approach) or speed (Particle Speed); the target colour reached so far as red | green
// halves; its blue half | the Color share as unorm16 << 16.
// Systems with an Even Shape Particles emitter (7.6) append two channels after those: the
// distance each particle had travelled at the start and at the end of its last step.
inline constexpr std::uint32_t kStateWords=11, kOrientedStateWords=14, kEventStateWords=19, kSplatStateWords=21;
inline constexpr std::uint32_t kGridFlowStateWords=5, kAvoidStateWords=1, kFormStateWords=4, kTravelStateWords=2;
inline constexpr std::uint32_t kMaximumStateWords=kSplatStateWords+kGridFlowStateWords+kAvoidStateWords+kFormStateWords+
    kTravelStateWords;
// The first Grid Flow channel, or zero for a system without Grid Flow.
[[nodiscard]] inline std::uint32_t grid_flow_channel(const core::Particle3DFrame& frame) {
  if(!frame.grid_flow)return 0;
  if(frame.splat_births)return kSplatStateWords;
  return frame.events?kEventStateWords:frame.oriented?kOrientedStateWords:kStateWords;
}
[[nodiscard]] inline std::uint32_t base_state_words(const core::Particle3DFrame& frame) {
  return frame.splat_births?kSplatStateWords:frame.events?kEventStateWords:frame.oriented?kOrientedStateWords:kStateWords;
}
// The Avoid channel, or zero for a system without Avoid.
[[nodiscard]] inline std::uint32_t avoid_channel(const core::Particle3DFrame& frame) {
  if(!frame.avoid)return 0;
  return base_state_words(frame)+(frame.grid_flow?kGridFlowStateWords:0U);
}
// The first Form channel, or zero for a system without Form.
[[nodiscard]] inline std::uint32_t form_channel(const core::Particle3DFrame& frame) {
  if(!frame.form)return 0;
  return base_state_words(frame)+(frame.grid_flow?kGridFlowStateWords:0U)+(frame.avoid?kAvoidStateWords:0U);
}
// The first travel channel, or zero for a system without one.
[[nodiscard]] inline std::uint32_t travel_channel(const core::Particle3DFrame& frame) {
  if(!frame.travel)return 0;
  return base_state_words(frame)+(frame.grid_flow?kGridFlowStateWords:0U)+(frame.avoid?kAvoidStateWords:0U)+
      (frame.form?kFormStateWords:0U);
}
[[nodiscard]] inline std::uint32_t state_words(const core::Particle3DFrame& frame) {
  return base_state_words(frame)+(frame.grid_flow?kGridFlowStateWords:0U)+(frame.avoid?kAvoidStateWords:0U)+
      (frame.form?kFormStateWords:0U)+(frame.travel?kTravelStateWords:0U);
}
// Trail histories (trails.comp): a release-time row, then per Trail rows of record count,
// occupant birth and head time, and `ring` rows of xyz-time samples (four words per slot).
[[nodiscard]] constexpr std::uint32_t trail_words(const core::Particle3DFrame& frame) {
  if(frame.trails.empty())return 0;
  std::uint32_t words=1;
  for(const auto& trail:frame.trails)words+=3+4*trail.ring;
  return words;
}
[[nodiscard]] bool compatible_history(const core::Particle3DFrame&,const State&);
[[nodiscard]] bool compatible_emission_prefix(const core::Particle3DFrame&,
    const core::Particle3DFrame&,std::uint32_t emitted_ticks);
}
