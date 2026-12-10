#pragma once
#include <cstddef>
#include <span>
#include <vector>

namespace vecto::core {
// Lossless F16 raster codec shared by the playback disk cache and FX Baker files.
// Empty result: compression failed.
[[nodiscard]] std::vector<std::byte> encode_half_planes(std::span<const std::byte> input);
// False when `input` is corrupt or does not decode to exactly `output.size()` bytes.
[[nodiscard]] bool decode_half_planes(std::span<const std::byte> input, std::span<std::byte> output);
} // namespace vecto::core
