#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <vector>
class SkImage;
class SkSurface;
namespace vecto::renderer::detail {
// Mirrors the push/root constants of flood_fill_compute.hlsl (30 words).
struct FloodFillDispatch {
  std::uint32_t width{}, height{}, pitch{}, phase{};
  std::uint32_t labels{}, pieces{}, records{}, extents{};
  std::uint32_t offsets{}, params{}, global{}, input_bottom_up{};
  std::uint32_t params_bottom_up{}, output{}, mode{}, output_kind{};
  std::uint32_t flags{}, seed{};
  std::int32_t shift_x{}, shift_y{};
  float minimum_units{}, tolerance{}, angle{}, variation{};
  float key_scale_x{}, key_scale_y{}, key_offset_x{}, key_offset_y{};
  float center_scale_x{}, center_scale_y{};
  [[nodiscard]] std::uint64_t bytes() const { return output + std::uint64_t(pitch) * height; }
};
static_assert(sizeof(FloodFillDispatch) == 30 * 4);

inline constexpr std::uint32_t kFloodFillWrapX = 1, kFloodFillWrapY = 2, kFloodFillParams = 4;

// What the dispatch labels: a classified image of `width` x `height` cell pixels.
struct FloodFillLayout {
  int width{}, height{};
  bool wrap_x{}, wrap_y{};
  bool gradient{}, params{};
};
// Buffer offsets for `layout`; an empty dispatch when the layout exceeds uint32 byte
// addressing or has no pixels. The caller fills in the settings words.
[[nodiscard]] FloodFillDispatch flood_fill_dispatch(const FloodFillLayout&);
[[nodiscard]] std::vector<std::uint32_t> flood_fill_phases(const FloodFillDispatch&);
// Output must be allocated with kTopLeft_GrSurfaceOrigin; inputs must be RGBA F16.
// `params` (Gradient Fields: angle turns, variation over 180) may be null.
[[nodiscard]] bool flood_fill_compute(SkSurface& output, const sk_sp<SkImage>& input,
    const sk_sp<SkImage>& params, const FloodFillDispatch&);
}
