#include "host_artwork.hpp"
#include "artwork_raster.hpp"
#include "vecto/color/rgb_space.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::solid {
HostArtworkLevels::HostArtworkLevels(unsigned width, unsigned height, core::RenderingSpace space,bool signed_prefix,bool source_values)
    : width_(width), height_(height),signed_prefix_(signed_prefix) {
  if (!width || !height || width>kArtworkMaxSide || height>kArtworkMaxSide) throw std::runtime_error("Invalid host artwork");
  const auto matrix=color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(space));
  std::copy(matrix.m,matrix.m+9,matrix_);
  if(source_values){std::fill(matrix_,matrix_+9,0.f);matrix_[0]=matrix_[4]=matrix_[8]=1.f;}
  levels_.resize(artwork_chain_texels(width,height));
}
void HostArtworkLevels::rows(unsigned y, std::span<const std::array<float,4>> pixels) {
  if (pixels.size()%width_ || y>height_ || pixels.size()/width_>height_-y) throw std::runtime_error("Invalid host artwork rows");
  const float* m=matrix_;
  auto* target=levels_.data()+std::size_t(y)*width_;
  for (std::size_t n=0;n<pixels.size();++n) {
    const auto& p=pixels[n];
    const float alpha=std::min(p[3],1.f);
    Pixel out{};
    if ((alpha>0 || signed_prefix_) && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) {
      float channel[3];
      for (unsigned row=0;row<3;++row) channel[row]=m[row*3]*p[0]+m[row*3+1]*p[1]+m[row*3+2]*p[2];
      out={channel[0],channel[1],channel[2],alpha};
    }
    target[n]=out;
  }
}
std::vector<Pixel> HostArtworkLevels::finish() && {
  auto* level=levels_.data();
  for (unsigned w=width_,h=height_;w>1 || h>1;w=(w+1)/2,h=(h+1)/2) {
    auto* next=level+std::size_t(w)*h;
    const unsigned nw=(w+1)/2,nh=(h+1)/2;
    for (unsigned y=0;y<nh;++y) for (unsigned x=0;x<nw;++x) {
      Pixel sum{};
      for (unsigned dy=0;dy<2;++dy) for (unsigned dx=0;dx<2;++dx) {
        const auto& p=level[std::size_t(std::min(2*y+dy,h-1))*w+std::min(2*x+dx,w-1)];
        sum.r+=p.r*.25f;sum.g+=p.g*.25f;sum.b+=p.b*.25f;sum.a+=p.a*.25f;
      }
      next[std::size_t(y)*nw+x]=sum;
    }
    level=next;
  }
  return std::move(levels_);
}
std::vector<Pixel> host_artwork_levels(std::span<const std::array<float,4>> rgba, unsigned width, unsigned height,
    core::RenderingSpace space) {
  if (!width || !height || rgba.size()!=std::size_t(width)*height) throw std::runtime_error("Invalid host artwork");
  HostArtworkLevels levels(width,height,space);
  levels.rows(0,rgba);
  return std::move(levels).finish();
}
}
