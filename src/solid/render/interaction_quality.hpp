#pragma once
#include <cmath>
#include <cstddef>
#include <algorithm>
#include <utility>

namespace vecto::solid {
// Round the raster down even for coprime viewport extents. The camera's film mapping
// retains the full image's projection independently of this integer pixel grid.
inline std::pair<unsigned,unsigned> preview_dimensions(unsigned width,unsigned height,unsigned divisor) {
  divisor=std::max(1u,divisor);
  return {std::max(1u,width/divisor),std::max(1u,height/divisor)};
}
// Transient preview policy. Reserve roughly half a 60 Hz frame for tracing;
// estimate full-resolution cost from recent batches, with hysteresis to avoid
// bouncing between resolutions. Geometry and transport quality never change.
class InteractionQuality {
public:
  static constexpr double batch_budget_ms=8;
  static constexpr double idle_seconds=.12;
  unsigned divisor() const { return divisor_; }
  bool measured() const { return full_ms_>0; }
  void observe(double batch_ms, unsigned rendered_divisor) {
    if (!std::isfinite(batch_ms) || batch_ms<=0) return;
    const auto full_ms=batch_ms*rendered_divisor*rendered_divisor;
    full_ms_=full_ms_==0 ? full_ms : .75*full_ms_+.25*full_ms;
    if (divisor_<4 && full_ms_>1.2*batch_budget_ms*divisor_*divisor_) divisor_*=2;
    else if (divisor_>1 && full_ms_<.7*batch_budget_ms*(divisor_/2)*(divisor_/2)) divisor_/=2;
  }
private:
  double full_ms_{};
  unsigned divisor_{1};
};
// Transient denoising policy: an early clean image, then time-bounded refreshes
// independent of sample count. Measured expensive filters yield during input. Whether
// to denoise at all is the artboard's Denoise setting (SolidRenderSettings::denoise).
class DenoiseCadence {
public:
  static constexpr double interval_seconds=.1;
  void reset() { last_attempt_=-1; }
  bool due(double now,bool idle,std::size_t pixels) const {
    return (last_attempt_<0 || now-last_attempt_>=interval_seconds) &&
        (idle || milliseconds_per_pixel_*double(pixels)<=InteractionQuality::batch_budget_ms);
  }
  void observe(double completed,double milliseconds,std::size_t pixels) {
    last_attempt_=completed;
    if (pixels) milliseconds_per_pixel_=milliseconds/double(pixels);
  }
private:
  double last_attempt_{-1},milliseconds_per_pixel_{};
};
}
