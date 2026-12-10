#pragma once
#include "vecto/core/physics_fluid.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
// Resolution changes preserve the physical walls and every particle's area.
inline void fit_fluid_grid(PhysicsFluidSettings& grid,double width,double height,double target) {
  if(!std::isfinite(width)||!std::isfinite(height)||!std::isfinite(target)||width<=0||height<=0||target<=0)
    throw std::runtime_error("FLIP: invalid tank dimensions or cell size");
  int x{},y{};
  for(int rows=1;rows<=128;++rows) {
    const double columns=width/height*rows;
    if(columns>=1&&columns<=128&&std::abs(columns-std::round(columns))<1e-8) { x=int(std::round(columns));y=rows;break; }
  }
  if(!x)throw std::runtime_error("FLIP: artboard aspect ratio exceeds the square-grid budget; use an integer-ratio artboard");
  const double count=std::max({1.,std::ceil(width/(x*target)),std::ceil(2./x),std::ceil(2./y)});
  if(count*count*x*y>double(kFluidMaxCells))throw std::runtime_error("FLIP: cell size exceeds the 16384-cell budget; increase Cell Size");
  grid.columns=x*int(count);grid.rows=y*int(count);grid.cell_size=width/grid.columns;
  if(grid.cell_size>10.)throw std::runtime_error("FLIP: effective cell size exceeds 10 metres");
}
} // namespace vecto::core
