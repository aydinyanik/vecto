#include "artwork_raster.hpp"
#include "scene.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::solid {
namespace {
// Rounds up, ignoring the floating-point excess of an exact product (1024.0000000001).
unsigned texels(double extent) noexcept {
  return unsigned(std::max(1.0,std::ceil(extent-1e-7*std::max(1.0,extent))));
}
}
ArtworkRaster artwork_raster(core::Rect world, double scale, unsigned max_side, std::size_t max_texels) noexcept {
  if (!(world.width>0) || !(world.height>0) || !std::isfinite(world.width) || !std::isfinite(world.height) ||
      !(scale>0) || !std::isfinite(scale) || !max_side || !max_texels) return {};
  scale=std::min(scale,double(max_side)/std::max(world.width,world.height));
  for (;;) {
    const auto width=texels(world.width*scale),height=texels(world.height*scale);
    if (std::size_t(width)*height<=max_texels || (width==1 && height==1))
      return {width,height,scale,width/scale,height/scale};
    scale*=std::min(.999,std::sqrt(double(max_texels)/(double(width)*height)));
  }
}
std::size_t artwork_chain_texels(unsigned width, unsigned height) noexcept {
  if (!width || !height) return 0;
  std::size_t total=0;
  for (;;) { total+=std::size_t(width)*height; if (width==1 && height==1) return total; width=(width+1)/2; height=(height+1)/2; }
}
double canvas_artwork_scale(core::Rect world) noexcept {
  const double longest=std::max(world.width,world.height);
  return longest>0 ? std::min(1.0,double(kCanvasArtworkMaxSide)/longest) : 0;
}
double fit_artwork_rasters(std::span<const core::Rect> worlds, std::span<const double> scales, unsigned max_side,
                           std::size_t max_texels, std::size_t budget, std::vector<ArtworkRaster>& rasters) {
  double factor=1;
  for (unsigned attempt=0;;++attempt) {
    rasters.clear();
    std::size_t total=0;
    for (std::size_t n=0;n<worlds.size();++n) {
      rasters.push_back(artwork_raster(worlds[n],(n<scales.size() ? scales[n] : 0)*factor,max_side,max_texels));
      total+=artwork_chain_texels(rasters.back().width,rasters.back().height);
    }
    // Every plane keeps at least one texel: a budget below the plane count cannot fit
    // (scene validation reports it).
    if (total<=budget || attempt==64) return factor;
    factor*=std::min(.98,std::sqrt(double(budget)/double(total)));
  }
}
}
