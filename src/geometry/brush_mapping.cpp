#include "vecto/core/brush_behavior.hpp"
#include "vecto/core/document_intents.hpp"
#include "brush_dynamics.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include <numbers>

namespace vecto::core {
void BrushImagePixels::assign(std::vector<std::uint8_t> bytes) {
  if (bytes.empty()) { data_.reset(); return; }
  auto shared = std::make_shared<Shared>();
  std::uint64_t key = 1469598103934665603ULL;
  const auto mix = [&](std::uint64_t value) { key = (key ^ value) * 1099511628211ULL; };
  mix(bytes.size());
  std::size_t i = 0;
  for (; i + 8 <= bytes.size(); i += 8) {
    std::uint64_t word{};
    for (std::size_t b = 0; b < 8; ++b) word |= std::uint64_t(bytes[i + b]) << (8 * b);
    mix(word);
  }
  for (; i < bytes.size(); ++i) mix(bytes[i]);
  shared->hash = key;
  shared->bytes = std::move(bytes);
  data_ = std::move(shared);
}
double sample_brush_curve(const BrushMapping& mapping,double input) noexcept {
  return std::clamp(evaluate_spline_profile(mapping.curve,std::clamp(input,0.,1.)).value_or(input),0.,1.);
}
double sample_brush_variation(const BrushMapping& mapping,double position,std::uint64_t seed,
    std::size_t lane,bool per_stroke) noexcept {
  // Smooth noise continues past the stroke end, for open-ended raster strokes.
  const double u=per_stroke ? 0:position;
  if(mapping.variation_method==BrushVariationMethod::independent)
    return brush_random(seed,std::size_t(std::clamp(u,0.,1.)*65536),lane);
  const auto& noise=mapping.variation_noise;
  const auto noise_seed=std::int32_t((std::uint64_t(std::uint32_t(noise.seed))+seed+lane*2654435761ULL)&0x7fffffffU);
  // Sample a continuous signal in stroke space, independent of tessellation or
  // stamp count. Offset lattice coordinates so per-stroke Perlin isn't always zero.
  return .5+.5*sample_scalar_noise(noise,{1,1},{u+11.371,7.193},noise_seed).value_or(0);
}
double sample_brush_mapping(const BrushMapping& mapping,double base,const BrushInput& input,
    double random,bool relative) noexcept {
  double signal{};
  const auto unit=[](double x){return x-std::floor(x);};
  // The random spread: up to Variation Minus below the value, Variation Plus above.
  const double spread=mapping.varies() ? std::lerp(-mapping.variation_minus,mapping.variation_plus,random) : 0;
  switch(mapping.control) {
    case BrushControl::none:return relative ? base*(1+spread) : base+spread;
    case BrushControl::pressure:signal=input.pressure;break;
    case BrushControl::direction:signal=input.direction;break;
    case BrushControl::distance:signal=input.distance/mapping.input_range;break;
    case BrushControl::tilt:signal=input.tilt;break;
    case BrushControl::tilt_direction:signal=input.tilt_direction;break;
    case BrushControl::velocity:signal=input.velocity/mapping.input_range;break;
    case BrushControl::curvature:signal=input.curvature;break;
    // Half a turn either way spans the input; no roll data sits at its middle.
    case BrushControl::roll:signal=.5+.5*input.roll;break;
    case BrushControl::noise:
      signal=.5+.5*sample_scalar_noise(mapping.noise,{1,1},{input.position+mapping.phase,0}).value_or(0);break;
    case BrushControl::sine_wave:
      signal=.5-.5*std::cos(2*std::numbers::pi*(input.position*mapping.cycles+mapping.phase));break;
    case BrushControl::custom_curve:
      signal=mapping.cycles==1 && mapping.phase==0 ? input.position : unit(input.position*mapping.cycles+mapping.phase);break;
  }
  const double mapped=std::lerp(mapping.minimum,mapping.maximum,sample_brush_curve(mapping,signal));
  return relative ? base*mapped*(1+spread) : mapped+spread;
}
} // namespace vecto::core

namespace vecto::geometry {
double brush_tilt_compression(const core::EvaluatedAppearanceEntry& entry,double u) {
  const auto& profile=entry.source_pressure_profile;
  if(!(entry.brush_tilt_size_compression>0) || profile.empty())return 1;
  return 1-std::clamp(entry.brush_tilt_size_compression,0.,1.)*
      brush_input(entry,1,u,{1,0},0,core::BrushControl::tilt).tilt;
}
core::BrushInput brush_input(const core::EvaluatedAppearanceEntry& entry,double pressure,double u,
    core::Point tangent,std::size_t contour,core::BrushControl control) {
  core::BrushInput input; input.pressure=pressure;input.position=u;
  // Most dynamics need only position or pressure. In particular, Noise must not
  // pay for two arc-length inversions and tablet interpolation on every stamp.
  if(control==core::BrushControl::direction)
    input.direction=std::atan2(tangent.y,tangent.x)/(2*std::numbers::pi)+.5;
  const auto& profile=entry.source_pressure_profile;
  if(!profile.empty() && (control==core::BrushControl::tilt || control==core::BrushControl::roll ||
      control==core::BrushControl::tilt_direction || control==core::BrushControl::velocity)) {
    const auto next=std::ranges::lower_bound(profile,u,{},&core::PathPressureKnot::position);
    const auto& b=next==profile.end() ? profile.back() : *next;
    const auto& a=next==profile.begin() ? b : *(next-1);
    const double t=std::clamp((u-a.position)/std::max(1e-9,b.position-a.position),0.,1.);
    if(control==core::BrushControl::velocity) input.velocity=std::lerp(a.velocity,b.velocity,t);
    else if(control==core::BrushControl::roll) input.roll=core::brush_roll_lerp(a.roll,b.roll,t);
    else {
      const double x=std::lerp(a.tilt_x,b.tilt_x,t),y=std::lerp(a.tilt_y,b.tilt_y,t);
      const double tilt=std::min(1.,std::hypot(x,y));
      input.tilt=core::brush_tilt_signal(tilt,entry.brush_tilt_cutoff);
      if(control==core::BrushControl::tilt_direction)
        input.tilt_direction=tilt>1e-6 ? std::atan2(y,x)/(2*std::numbers::pi)+.5 : 0;
    }
  }
  if((control==core::BrushControl::distance || control==core::BrushControl::curvature) &&
      entry.path_length_table && contour<entry.path_length_table->contours.size()) {
    const auto& table=*entry.path_length_table;const double length=table.contours[contour].length;
    input.distance=u*length;
    if(control!=core::BrushControl::curvature)return input;
    const double du=std::min(.05,std::max(.0001,entry.stroke_width*.1/std::max(1.,length)));
    const double lo=std::max(0.,u-du),hi=std::min(1.,u+du);
    const auto a=path_tangent_at(table,path_coordinate_at(table,contour,lo));
    const auto b=path_tangent_at(table,path_coordinate_at(table,contour,hi));
    const double turn=std::abs(std::atan2(a.x*b.y-a.y*b.x,a.x*b.x+a.y*b.y));
    input.curvature=std::clamp(turn*entry.stroke_width/std::max(.001,(hi-lo)*length),0.,1.);
  }
  return input;
}
}
