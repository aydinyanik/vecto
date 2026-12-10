#pragma once
#include "scene.hpp"

namespace vecto::solid {
// Render-worker policy, not authored scene state. Zero threshold requests exact,
// uniform sampling (references/exports); the interactive preview uses 1%.
struct AdaptiveSampling {
  float noise_threshold{};
  unsigned min_samples{32};
  friend bool operator==(AdaptiveSampling,AdaptiveSampling)=default;
};
// The defaults of the layer 3D settings (core::Layer3DIntent): 1% adaptive
// sampling after 32 samples, and interactive accumulation stops at 1,024 samples.
inline constexpr AdaptiveSampling preview_sampling{.01f,32};
inline constexpr unsigned preview_sample_ceiling=1024;
struct SamplingProgress { unsigned active_pixels{}; double average_samples{}; };
struct AdaptiveMoments {
  float color{},alpha{},baseline{},with_objects{},weight{};
  unsigned stable_checks{};
};

#if defined(__CUDACC__)
#define SOLID_SAMPLING_DEVICE __device__
#else
#define SOLID_SAMPLING_DEVICE
#endif
SOLID_SAMPLING_DEVICE inline Vec3 sampling_rgb(Pixel p) {return {p.r,p.g,p.b};}

// Welford's centered second moment, using the existing film sum as the mean.
// RGB variance (not luminance alone) also detects chromatic noise. Test a 2-sigma
// standard error against relative RGB error, with a .001 absolute floor at 1%.
SOLID_SAMPLING_DEVICE inline bool sampling_color(float& moment,Vec3 sum,Vec3 value,
    unsigned count,float threshold_squared) {
  const auto previous=count>1 ? 1.f/float(count-1) : 0.f;
  const Vec3 delta{value.x-sum.x*previous,value.y-sum.y*previous,value.z-sum.z*previous};
  moment+=(delta.x*delta.x+delta.y*delta.y+delta.z*delta.z)*(1.f-1.f/float(count));
  const Vec3 mean{(sum.x+value.x)/count,(sum.y+value.y)/count,(sum.z+value.z)/count};
  const auto squared=mean.x*mean.x+mean.y*mean.y+mean.z*mean.z;
  return 4.f*moment<=threshold_squared*float(count)*float(count-1)*(squared>.01f ? squared : .01f);
}
SOLID_SAMPLING_DEVICE inline bool sampling_mask(float& moment,float sum,float value,
    unsigned count,float threshold_squared) {
  const auto delta=value-(count>1 ? sum/float(count-1) : 0.f);
  moment+=delta*delta*(1.f-1.f/float(count));
  return 4.f*moment<=threshold_squared*float(count)*float(count-1);
}
SOLID_SAMPLING_DEVICE inline void observe_sample(AdaptiveMoments& moments,AdaptiveSampling settings,
    Pixel sum,Pixel value,unsigned count,const ReceiverLighting* receiver=nullptr,const ReceiverLighting* incoming=nullptr) {
  const auto threshold_squared=settings.noise_threshold*settings.noise_threshold;
  bool quiet=sampling_color(moments.color,sampling_rgb(sum),sampling_rgb(value),count,threshold_squared);
  quiet=sampling_mask(moments.alpha,sum.a,value.a,count,threshold_squared) && quiet;
  // Catcher films: both receiver estimates and the receiver weight converge too.
  if (receiver && incoming) {
    quiet=sampling_color(moments.baseline,receiver->baseline,incoming->baseline,count,threshold_squared) && quiet;
    quiet=sampling_color(moments.with_objects,receiver->with_objects,incoming->with_objects,count,threshold_squared) && quiet;
    quiet=sampling_mask(moments.weight,receiver->weight,incoming->weight,count,threshold_squared) && quiet;
  }
  // A newly discovered outlier reactivates a neighboring pixel immediately.
  if (!quiet) moments.stable_checks=0;
  else if (count>=settings.min_samples && count>=8 && count%8==0)
    moments.stable_checks+=moments.stable_checks<2;
}
SOLID_SAMPLING_DEVICE inline bool sampling_active(const AdaptiveMoments* moments,unsigned pixel,
    unsigned width,unsigned height) {
  const auto x=pixel%width,y=pixel/width;
  // One-pixel dilation keeps edges and the neighborhood of unresolved paths live.
  for (unsigned row=y ? y-1 : 0;row<height && row<=y+1;++row)
    for (unsigned col=x ? x-1 : 0;col<width && col<=x+1;++col)
      if (moments[row*width+col].stable_checks<2) return true;
  return false;
}
#undef SOLID_SAMPLING_DEVICE
}
