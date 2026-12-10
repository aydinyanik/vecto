#include "flip_fluid_boundaries.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::physics::flip {
BoundaryIndex::BoundaryIndex(std::span<const BoundaryBounds> bounds,double cell) {
  if(bounds.empty()||!(cell>0))return;
  // Registration is inflated beyond every caller's epsilon (cell*1e-5), and
  // bins are monotonic in each axis, so no overlapping piece can be missed.
  const double margin=cell*1e-3;
  Point low=bounds.front().low,high=bounds.front().high;
  for(const auto& b:bounds) {
    low={std::min(low.x,b.low.x),std::min(low.y,b.low.y)};
    high={std::max(high.x,b.high.x),std::max(high.y,b.high.y)};
  }
  origin_={low.x-margin,low.y-margin};
  // Keep the table bounded for colliders far larger than the fluid cells.
  cell_=std::max(cell,std::max(high.x-low.x,high.y-low.y)/256);
  columns_=std::max(1,int((high.x-low.x+2*margin)/cell_)+1);
  rows_=std::max(1,int((high.y-low.y+2*margin)/cell_)+1);
  std::vector<std::uint32_t> counts(std::size_t(columns_)*rows_+1);
  const auto each=[&](const BoundaryBounds& b,auto&& visit) {
    const int x0=column(b.low.x-margin),x1=column(b.high.x+margin);
    const int y0=row(b.low.y-margin),y1=row(b.high.y+margin);
    for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x)visit(std::size_t(y)*columns_+x);
  };
  for(const auto& b:bounds)each(b,[&](std::size_t bin){++counts[bin+1];});
  for(std::size_t i=1;i<counts.size();++i)counts[i]+=counts[i-1];
  start_=counts;pieces_.resize(counts.back());
  for(std::uint32_t n=0;n<bounds.size();++n)each(bounds[n],[&](std::size_t bin){pieces_[counts[bin]++]=n;});
}
int BoundaryIndex::column(double x) const {
  return std::clamp(int(std::floor((x-origin_.x)/cell_)),0,columns_-1);
}
int BoundaryIndex::row(double y) const {
  return std::clamp(int(std::floor((y-origin_.y)/cell_)),0,rows_-1);
}
void BoundaryIndex::query(Point low,Point high,std::vector<std::uint32_t>& pieces) const {
  pieces.clear();
  if(!columns_)return;
  const int x0=column(low.x),x1=column(high.x),y0=row(low.y),y1=row(high.y);
  for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
    const auto bin=std::size_t(y)*columns_+x;
    pieces.insert(pieces.end(),pieces_.begin()+start_[bin],pieces_.begin()+start_[bin+1]);
  }
  if(x0!=x1||y0!=y1) {std::ranges::sort(pieces);pieces.erase(std::unique(pieces.begin(),pieces.end()),pieces.end());}
}
} // namespace vecto::physics::flip
