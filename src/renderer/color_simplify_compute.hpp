#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <vector>
class SkImage;
class SkSurface;
namespace vecto::core { struct ColorSimplifySettings; }
namespace vecto::renderer::detail {
struct ColorSimplifyDispatch {
  std::uint32_t width{}, height{}, pitch{}, phase{};
  std::uint32_t parents{}, stats{}, distances{}, neighbors{};
  std::uint32_t output{}, input_bottom_up{}, output_bottom_up{}, output_mode{};
  float minimum_area{}, tolerance{}, lightness{}, chroma{};
  float outline_width{}, outline_r{}, outline_g{}, outline_b{}, outline_a{};
  std::uint32_t control{};  // indirect group counts written by merge rounds
  [[nodiscard]] std::uint64_t bytes() const { return output + std::uint64_t(pitch)*height; }
};
[[nodiscard]] ColorSimplifyDispatch color_simplify_dispatch(int width, int height,
    double scale, const core::ColorSimplifySettings& settings);
[[nodiscard]] std::vector<std::uint32_t> color_simplify_phases(const ColorSimplifyDispatch&);
// Output must be allocated with kTopLeft_GrSurfaceOrigin (compute_surface).
// Backend adapters share the same shader and dispatch plan. Return false on
// allocation/device failure; callers report an effect failure, never a CPU substitute.
[[nodiscard]] bool color_simplify_compute(SkSurface&, const sk_sp<SkImage>&, ColorSimplifyDispatch);
}
