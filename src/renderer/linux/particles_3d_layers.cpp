#include "particles_3d_layers.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
namespace vecto::renderer::particles3d {
std::array<float,16> projection_rows(const core::CameraView& camera,const core::SpatialMatrix& output) {
  const auto lens=core::camera_intrinsics(camera);const auto m=core::compose(camera.world_to_view,output).m;
  std::array<float,16> projection{};
  for(unsigned i=0;i<4;++i) {
    const double w=lens.orthographic?(i==3?1.:0.):m[8+i];
    projection[i]=float(2*lens.fx/camera.width*m[i]+(2*lens.cx/camera.width-1)*w);
    projection[4+i]=float(2*lens.fy/camera.height*m[4+i]+(2*lens.cy/camera.height-1)*w);
    projection[8+i]=float(w);projection[12+i]=float(m[8+i]);
  }
  return projection;
}
std::optional<DepthLayers> depth_layers(const core::Particle3DFrame& frame,
    std::uint32_t width,std::uint32_t height,bool points,std::uint32_t samples) {
  DepthLayers result;
  const auto& camera=frame.camera;const auto& lens=camera.lens;
  const bool enabled=lens.depth_of_field && camera.clip_depth && !points;
  const double near=enabled?camera.near_depth():-1e30,far=enabled?camera.far_depth():1e30;
  if(!width || !height || !std::isfinite(near) || !std::isfinite(far) || !(near<far))return {};
  std::vector<double> boundaries{near,far};
  double focus{},scale{};
  result.perspective=lens.projection==core::CameraProjection::perspective;
  if(enabled) {
    focus=core::length_to_pixels(lens.focus_distance,core::LengthUnit::centimeters);
    const double focal=core::length_to_pixels(lens.focal_length,core::LengthUnit::millimeters);
    const auto intrinsics=core::camera_intrinsics(camera);
    // Particle images are in artboard raster space, before board_to_world.
    const double raster=std::sqrt(double(width)/camera.width*double(height)/camera.height);
    scale=focal/lens.f_stop*std::abs(intrinsics.fy)*raster/std::max(focal*1e-6,focus-focal);
    if(!(near>0) || !std::isfinite(focus) || !std::isfinite(scale) || scale<0 ||
        scale>std::numeric_limits<float>::max())return {};
    // N aperture samples are about (c/2)·sqrt(pi/N) apart; a residual Gaussian of half
    // that spacing hides them (ripple under 1%). One sample keeps the analytic blur.
    if(samples){result.lens_scale=float(scale);scale*=std::min(1.,std::sqrt(std::numbers::pi/(2.*samples)));}
    const auto insert=[&](double z){if(z>near && z<far && std::isfinite(z))boundaries.push_back(z);};
    const auto diameter=[&](double z){return scale*std::abs(z-focus)/(result.perspective?z:1.);};
    const double maximum=std::max(diameter(near),diameter(far));
    if(!std::isfinite(maximum) || maximum>std::numeric_limits<float>::max()/8)return {};
    // Float-bounded loop: at most 128 octaves, including extreme authored lenses.
    for(double c=1;c<maximum;c*=2) {
      if(result.perspective) {
        insert(scale*focus/(scale+c));
        if(scale>c)insert(scale*focus/(scale-c));
      } else if(scale>0) {insert(focus-c/scale);insert(focus+c/scale);}
    }
  }
  result.focus=float(focus);result.coc_scale=float(scale);
  std::sort(boundaries.begin(),boundaries.end());
  // Match shader precision: remove intervals collapsed by float rounding.
  std::vector<float> edges;for(double z:boundaries)if(edges.empty() || float(z)>edges.back())edges.push_back(float(z));
  if(edges.size()<2)return {};
  for(std::size_t i=1;i<edges.size();++i) {
    const auto sigma=[&](float z){return double(result.coc_scale*std::abs(z-result.focus)/(result.perspective?z:1.f)/std::sqrt(8.f));};
    const double a=enabled?sigma(edges[i-1]):0,b=enabled?sigma(edges[i]):0;
    const double minimum=edges[i-1]<=focus && focus<=edges[i]?0:std::min(a,b);
    const double maximum=std::max(a,b);
    // Gaussian: three sigma reach at least four layer pixels. Aperture bokeh keeps its edge
    // (one layer pixel of filter) crisp: the iris radius stays at least 12 layer pixels.
    const bool aperture=enabled && !samples && lens.bokeh==core::CameraBokeh::aperture;
    const auto coarse=[&](double d){return aperture?minimum*std::numbers::sqrt2/d>=12:minimum*3/d>=4;};
    double divisor=1;
    while(divisor*2<=std::max(width,height) && coarse(divisor*2))divisor*=2;
    DepthLayer layer{edges[i-1],edges[i],float(1/divisor),std::nextafter(float(maximum),std::numeric_limits<float>::infinity())};
    layer.width=std::uint32_t(std::ceil(width/divisor));layer.height=std::uint32_t(std::ceil(height/divisor));
    // Full-resolution layers sample exact pixel centers during composition. Their
    // ordered E/T blend can share one raster; tile sorting retains full depth/ID.
    // Do not merge reduced rasters: interpolation and E/T composition do not commute.
    if(layer.inverse_scale==1 && !result.layers.empty() && result.layers.back().inverse_scale==1) {
      auto& previous=result.layers.back();previous.far_depth=layer.far_depth;
      previous.maximum_sigma=std::max(previous.maximum_sigma,layer.maximum_sigma);continue;
    }
    result.layers.push_back(layer);
  }
  std::uint64_t tiles{},pixels{};
  for(auto& layer:result.layers) {
    layer.tiles_x=(layer.width+15)/16;layer.tile_offset=std::uint32_t(tiles);layer.pixel_offset=std::uint32_t(pixels);
    tiles+=std::uint64_t(layer.tiles_x)*((layer.height+15)/16);pixels+=std::uint64_t(layer.width)*layer.height;
    if(tiles>UINT32_MAX/4 || pixels>UINT32_MAX/5)return {};
  }
  result.tiles=std::uint32_t(tiles);result.pixels=std::uint32_t(pixels);return result;
}
} // namespace vecto::renderer::particles3d
