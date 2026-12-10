#pragma once
// The Material variant of a particle compute kernel (shader-graph.md SG-005): the same SPIR-V with
// the specialization constant kParticleMaterial (constant_id 0, particle_material.glsl) on. Systems
// without a Material keep the kernel's own pipeline, whose machine code the driver builds with the
// constant off, so their cost does not change. The variant is created by the first frame that shows
// a Material: without a driver cache entry that compile takes minutes for `tiles` (the interpreter is
// inlined), so sessions and tests without Materials never pay it; later runs read the driver cache.
#include "particles_3d_kernels_spirv.hpp"
#include <vulkan/vulkan_core.h>
#include <atomic>
namespace vecto::renderer::particles3d {
// A compute pipeline of `kernel` in `layout` with kParticleMaterial = `material`; null on failure.
[[nodiscard]] VkPipeline create_particle_kernel(VkDevice,VkPipelineLayout,Kernel,bool material);
class MaterialPipeline final {
 public:
  MaterialPipeline()=default;
  MaterialPipeline(const MaterialPipeline&)=delete;
  MaterialPipeline& operator=(const MaterialPipeline&)=delete;
  ~MaterialPipeline();
  // Names the kernel and layout the variant is created from. `layout` must outlive this object.
  void start(VkDevice,VkPipelineLayout,Kernel);
  // The Material variant, created on the first call; null when it failed (not retried). Called
  // from Cache::prepare_materials' worker, so drawing threads never wait for the compile.
  [[nodiscard]] VkPipeline get();
  // The variant once get() has finished, else null; never compiles.
  [[nodiscard]] VkPipeline ready() const noexcept {return done_.load(std::memory_order_acquire)?pipeline_:VK_NULL_HANDLE;}
  // Destroys the variant. Owners call it before freeing the layout.
  void reset();
 private:
  VkDevice device_{};
  VkPipelineLayout layout_{};
  Kernel kernel_{};
  bool attempted_{};
  std::atomic<bool> done_{};
  VkPipeline pipeline_{};
};
} // namespace vecto::renderer::particles3d
