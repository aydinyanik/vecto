#pragma once
#include "vecto/core/optical_flow_analysis.hpp"
#include <memory>
#include <string>
#include <string_view>
#include <vector>
namespace vecto::core {
// Compact lossless-after-quantization storage of one analysis grid: movement in
// 1/32-cell fixed point and 4-bit confidence, each predicted from decoded
// neighbors (LOCO-I median predictor), byte-split and compressed with zstd.
[[nodiscard]] std::string encode_optical_flow_grid(const OpticalFlowGrid&);
// Each part (motion, forward, inverse with its confidence) is compressed on its own,
// so decoding reads only the requested kOpticalFlow* parts.
[[nodiscard]] std::shared_ptr<const OpticalFlowGrid> decode_optical_flow_grid(std::string_view,
    std::uint8_t parts = kOpticalFlowAllParts);
// The grid exactly as decoding reproduces it (quantized movement and confidence).
void quantize_optical_flow_grid(OpticalFlowGrid&);
// One two-channel flow field with the same coding (kept for accumulation).
[[nodiscard]] std::string encode_optical_flow_field(std::uint32_t width, std::uint32_t height, const std::vector<float>&);
[[nodiscard]] std::vector<float> decode_optical_flow_field(std::string_view, std::uint32_t& width, std::uint32_t& height);
void quantize_optical_flow_field(std::vector<float>&);
} // namespace vecto::core
