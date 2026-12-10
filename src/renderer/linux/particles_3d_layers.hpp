#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include <optional>
namespace vecto::renderer::particles3d {
// Disjoint camera-depth intervals, ordered near to far. Coordinates and sigma
// are output-raster pixels; inverse_scale maps them into this layer's raster.
struct DepthLayer final {
  float near_depth{},far_depth{},inverse_scale{1},maximum_sigma{};
  std::uint32_t width{},height{},tiles_x{},tile_offset{},pixel_offset{};
};
struct DepthLayers final {
  std::vector<DepthLayer> layers;
  // coc_scale drives the analytic Gaussian layers. Sampled output offsets each pass
  // by the full card CoC (lens_scale) and keeps only the residual blur of one
  // aperture share in coc_scale, so its layers are sharper.
  float focus{},coc_scale{},lens_scale{};
  bool perspective{};
  std::uint32_t tiles{},pixels{};
};
// Clip-space rows x, y, w and camera-forward depth for state coordinates mapped
// by `output` (state to output world), as the GPU projection table stores them.
[[nodiscard]] std::array<float,16> projection_rows(const core::CameraView&,const core::SpatialMatrix& output);
[[nodiscard]] std::optional<DepthLayers> depth_layers(const core::Particle3DFrame&,
    std::uint32_t width,std::uint32_t height,bool points,std::uint32_t samples=0);
} // namespace vecto::renderer::particles3d
