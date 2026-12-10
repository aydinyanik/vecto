#include "vecto/core/optical_flow_estimation.hpp"
#include <mutex>
namespace vecto::core {
namespace { std::mutex mutex; OpticalFlowEstimatorFactory factory; OpticalFlowLumaSource luma_source; }
void install_optical_flow_estimator(OpticalFlowEstimatorFactory value) { std::lock_guard lock(mutex); factory = std::move(value); }
bool optical_flow_available() { std::lock_guard lock(mutex); return bool(factory); }
std::unique_ptr<OpticalFlowEstimator> make_optical_flow_estimator() {
  OpticalFlowEstimatorFactory copy;
  { std::lock_guard lock(mutex); copy = factory; }
  return copy ? copy() : nullptr;
}
void install_optical_flow_luma_source(OpticalFlowLumaSource value) { std::lock_guard lock(mutex); luma_source = std::move(value); }
OpticalFlowCarriedLuma optical_flow_carried_luma(const ImagePixels& pixels) {
  OpticalFlowLumaSource copy;
  { std::lock_guard lock(mutex); copy = luma_source; }
  return copy ? copy(pixels) : OpticalFlowCarriedLuma{};
}
} // namespace vecto::core
