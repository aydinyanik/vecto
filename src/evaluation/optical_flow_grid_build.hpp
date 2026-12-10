#pragma once
#include "vecto/core/optical_flow_analysis.hpp"
namespace vecto::core {
// One Per Frame grid from a unique frame pair: `forward` maps `from` to `to` and
// `backward` maps `to` back to `from` (two floats per pixel). Movement is divided
// by `gap`, the source frames the pair spans. Adds forward/backward confidence,
// scene-cut detection and robust dominant (camera) motion.
[[nodiscard]] OpticalFlowGrid build_optical_flow_grid(const OpticalFlowLuma& from, const OpticalFlowLuma& to,
    const std::vector<float>& forward, const std::vector<float>& backward, double gap);
// Robust dominant (camera) movement of a displacement field: confidence-weighted
// median translation and a Huber-reweighted similarity fit (OpticalFlowGrid convention).
void fit_optical_flow_camera(std::uint32_t width, std::uint32_t height, const std::vector<float>& motion,
    const std::vector<std::uint8_t>& confidence, std::array<float, 2>& translation, std::array<float, 6>& similarity);
} // namespace vecto::core
