#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <vector>
class SkImage;
class SkSurface;
namespace vecto::core { struct RemoveSmallDetailsSettings; }
namespace vecto::renderer::detail {
// Mirrors the push/root constants of remove_small_details_compute.hlsl.
struct RemoveSmallDetailsDispatch {
  std::uint32_t width{}, height{}, pitch{}, phase{};
  std::uint32_t labels{}, classes{}, areas{}, sums{};
  std::uint32_t choices{}, output{}, input_bottom_up{}, mode{};
  std::uint32_t picked{}, target{};
  float maximum_area{}, threshold{}, tolerance{}, target_r{};
  float target_g{}, target_b{};
  [[nodiscard]] std::uint64_t bytes() const { return output + std::uint64_t(pitch)*height; }
};
// Area is converted from local square units to raster pixels at `scale`.
// Invalid dimensions or a layout beyond uint32 byte addressing return an empty dispatch.
[[nodiscard]] RemoveSmallDetailsDispatch remove_small_details_dispatch(int width, int height,
    double scale, const core::RemoveSmallDetailsSettings& settings);
[[nodiscard]] std::vector<std::uint32_t> remove_small_details_phases(const RemoveSmallDetailsDispatch&);
// Output must be allocated with kTopLeft_GrSurfaceOrigin; input must be RGBA F16.
[[nodiscard]] bool remove_small_details_compute(SkSurface&, const sk_sp<SkImage>&, const RemoveSmallDetailsDispatch&);
}
