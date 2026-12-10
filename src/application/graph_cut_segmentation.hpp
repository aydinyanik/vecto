#pragma once
// Classical scribble segmentation (GrabCut-style): Keep strokes seed a foreground
// color model, everything else the background model; a contrast-sensitive graph
// cut labels the pixels and both models are refit from the cut. Strokes are hard
// constraints. Used when the optional AI model is not installed.
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::application::detail {
// `rgb` is interleaved sRGB bytes; `keep` and `remove` are coverage bytes (>= 128
// counts). Returns one byte per pixel: 1 foreground, 0 background. `probable`,
// when given, also starts its pixels as foreground without fixing them, like
// GrabCut's rectangle; Keep may then be empty.
[[nodiscard]] std::vector<std::uint8_t> graph_cut_segment(int width, int height, std::span<const std::uint8_t> rgb,
    std::span<const std::uint8_t> keep, std::span<const std::uint8_t> remove, int iterations = 3,
    std::span<const std::uint8_t> probable = {});
// Seeds for a graph cut without foreground strokes: 255 for every pixel outside
// `background` (bytes >= 128) whose color differs clearly from all of the
// background's representative colors, else 0.
[[nodiscard]] std::vector<std::uint8_t> distinct_from_background(int width, int height, std::span<const std::uint8_t> rgb,
                                                                 std::span<const std::uint8_t> background);
} // namespace vecto::application::detail
