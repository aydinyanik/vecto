#include "turbulence_curl.hpp"
#include "scalar_noise_evaluator.hpp"

#include <cmath>

namespace vecto::core {
std::optional<SpatialPoint> sample_turbulence_curl(const ScalarNoiseSettings& noise,
    SpatialPoint p, const std::array<SpatialPoint,3>& axes, bool spatial) noexcept {
  // Default frequency keeps the default force unchanged; wavelength edits do not
  // multiply curl strength. Warp frequency remains independent in a 1 m domain.
  const double scale=ScalarNoiseSettings{}.frequency/noise.frequency;
  if(!std::isfinite(scale)||scale<=0)return std::nullopt;
  // Fixed central differences in artboard space commute, so div(curl A) cancels
  // even under nonuniform force placement. Do not normalize the resulting vector:
  // position-dependent normalization would introduce divergence. Scale the
  // potential instead to keep the strength independent of the noise wavelength.
  const double h=scale/1024.;
  const auto potential=[&](unsigned component,SpatialPoint q)->std::optional<double> {
    const auto sample=[&](Point v){return sample_scalar_noise(noise,{1,1},v);};
    if(!spatial)return sample({q.x,q.y}); // planar scalar stream function A.z
    if(component==1) {q.x+=19.193;q.y-=73.731;q.z+=31.17;}
    else if(component==2) {q.x-=47.113;q.y+=11.317;q.z-=19.193;}
    return sample_scalar_noise_volume(noise,{q.x,q.y,q.z});
  };
  const auto derivative=[&](unsigned component,unsigned axis)->std::optional<double> {
    const auto d=axes[axis];
    const auto a=potential(component,{p.x+h*d.x,p.y+h*d.y,p.z+h*d.z});
    const auto b=potential(component,{p.x-h*d.x,p.y-h*d.y,p.z-h*d.z});
    if(!a||!b)return std::nullopt;
    const double value=(*a-*b)*(scale/(2*h));
    return std::isfinite(value)?std::optional{value}:std::nullopt;
  };
  const auto zy=derivative(2,1),zx=derivative(2,0);
  if(!zy||!zx)return std::nullopt;
  if(!spatial)return SpatialPoint{*zy,-*zx,0};
  const auto yz=derivative(1,2),xz=derivative(0,2),yx=derivative(1,0),xy=derivative(0,1);
  if(!yz||!xz||!yx||!xy)return std::nullopt;
  return SpatialPoint{*zy-*yz,*xz-*zx,*yx-*xy};
}
} // namespace vecto::core
