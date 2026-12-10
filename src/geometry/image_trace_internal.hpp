#pragma once
#include "vecto/geometry/image_trace.hpp"

#include <array>

namespace vecto::geometry::image_trace_detail {
inline constexpr std::size_t maximum_pixels = 16'777'216;
inline constexpr std::size_t maximum_regions = 65'536;
inline constexpr std::size_t maximum_edges = 4'000'000;
inline constexpr std::size_t maximum_elements = 1'000'000;
struct Region final {
  std::uint32_t count{}, left{}, top{}, right{}, bottom{};
  double r{}, g{}, b{}, a{};
  core::Color color{}; // Shared palette paint; local averages above reconstruct edges only.
};
struct Segmentation final {
  std::uint32_t width{}, height{};
  std::vector<std::uint32_t> labels;
  std::vector<std::uint8_t> thickness;
  std::vector<std::uint32_t> color_sources;
  std::vector<Region> regions; // Index zero is transparent / excluded space.
  std::string error;
};
// Float copy of the traced image: segmentation compares and averages each
// pixel many times, so the half-float storage is converted once per trace.
struct TracePixels final {
  std::uint32_t width{}, height{};
  std::vector<std::array<float, 4>> rgba;
};
inline void parallel(const ImageTraceParallel& run, std::size_t size,
    const std::function<void(std::size_t, std::size_t)>& work) {
  if (run) run(size, work); else work(0, size);
}
Segmentation segment(const TracePixels&, const core::ImageTraceIntent&,
                     const ImageTraceParallel&);
std::vector<std::uint32_t> edge_color_sources(const TracePixels&, const ImageTraceParallel&);
ImageTraceResult contours(const Segmentation&, const TracePixels&, const core::ImageTraceIntent&,
                          const ImageTraceParallel&);
} // namespace vecto::geometry::image_trace_detail
