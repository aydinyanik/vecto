#pragma once
// Object particles for the path tracer (particles-3d.md 8.7): after a system simulated,
// object_export.comp writes one record per live Object particle into host memory, which the
// CPU turns into the path tracer's instances once the submission completed. Nothing waits for
// it interactively; output waits.
#include "particles_3d_vulkan.hpp"

#include <cstdint>
#include <memory>

namespace vecto::renderer::particles3d {

inline constexpr std::uint32_t kObjectRecordWords = 16;
// Records of a system whose copies' Materials read their particle (SG-006): age, lifespan, velocity.
inline constexpr std::uint32_t kObjectParticleRecordWords = 24;
// The most Object particles of one system the path tracer receives; a system with more shows
// the first ones exported, in no particular order.
inline constexpr std::uint32_t kMaximumObjectRecords = 1'000'000;

// One export in flight or completed: a header record (word 0 counts the system's Object
// particles) and up to `capacity` records in host-visible memory.
struct ObjectReadback final {
  ObjectReadback() = default;
  ObjectReadback(const ObjectReadback&) = delete;
  ObjectReadback& operator=(const ObjectReadback&) = delete;
  ~ObjectReadback();

  std::shared_ptr<Buffer> records;
  std::uint32_t capacity{};
  std::uint32_t record_words{kObjectRecordWords};  // kObjectParticleRecordWords with particle data.
  // Every live particle of any look (File > Export 3D Layer), not only Object particles.
  bool every{};
  VkDevice device{};
  VkFence fence{};  // Signals once the export's submission and everything before it completed.
};

// Host-visible memory for an export of `bytes`, of a host-cached type where the device has one:
// the CPU reads every record, and on Windows allocating the non-cached type costs 28 ms per MiB.
// Null when the staging budget or the device cannot hold it.
[[nodiscard]] std::shared_ptr<Buffer> allocate_object_records(const VulkanDevices& gpu, VkDeviceSize bytes,
                                                              const std::shared_ptr<solid::RenderBudget>& budget);

}  // namespace vecto::renderer::particles3d
