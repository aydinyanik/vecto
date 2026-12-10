#pragma once
#include <chrono>
#include <functional>
#include <memory>
namespace vecto::renderer::linux_platform {class SharedVulkanContext;}
namespace vecto::gltf_probe {
// Diagnostic UI-queue timestamps. Polls availability without CPU/GPU waits.
class CompositionTiming final {
 public:
  explicit CompositionTiming(std::shared_ptr<renderer::linux_platform::SharedVulkanContext>);
  ~CompositionTiming();
  unsigned begin(std::chrono::steady_clock::time_point,std::function<void(double,double)>);
  void end(unsigned);
  void poll();
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
