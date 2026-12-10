// LOTTIE-001/007 compositing: true Lottie alpha, native layer blend modes and the
// Gaussian Blur effect. Qualified players (lottie-web SVG, Skottie) composite
// sRGB-encoded values; Vecto composites in linear light. Every native mapping is
// measured against Vecto's linear-light result for the concrete colors involved.
#include "lottie_internal.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/effect_animation.hpp"
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
using Rgb=std::array<double,3>;
double decode(double v) {return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);}
double encode(double v) {v=std::clamp(v,0.,1.);return v<=.0031308?12.92*v:1.055*std::pow(v,1/2.4)-.055;}
Rgb rgb(Color c) {c=color_in_space(c,ColorSpace::srgb);return {std::clamp(c.red,0.,1.),std::clamp(c.green,0.,1.),std::clamp(c.blue,0.,1.)};}
Rgb linear(Rgb c) {return {decode(c[0]),decode(c[1]),decode(c[2])};}
Rgb encoded(Rgb c) {return {encode(c[0]),encode(c[1]),encode(c[2])};}
double difference(Rgb a,Rgb b) {
  return std::max({std::abs(std::clamp(a[0],0.,1.)-std::clamp(b[0],0.,1.)),std::abs(std::clamp(a[1],0.,1.)-std::clamp(b[1],0.,1.)),
      std::abs(std::clamp(a[2],0.,1.)-std::clamp(b[2],0.,1.))});
}
// W3C Compositing and Blending Level 1 (SkBlendMode and CSS mix-blend-mode), B(Cb, Cs).
double separable(BlendMode mode,double b,double s) {
  const auto hard=[](double b,double s) {return s<=.5?b*2*s:b+(2*s-1)-b*(2*s-1);};
  switch(mode) {
    case BlendMode::multiply:return b*s;
    case BlendMode::screen:return b+s-b*s;
    case BlendMode::overlay:return hard(s,b);
    case BlendMode::darken:return std::min(b,s);
    case BlendMode::lighten:return std::max(b,s);
    case BlendMode::color_dodge:return b<=0?0:s>=1?1:std::min(1.,b/(1-s));
    case BlendMode::color_burn:return b>=1?1:s<=0?0:1-std::min(1.,(1-b)/s);
    case BlendMode::hard_light:return hard(b,s);
    case BlendMode::soft_light: {
      if(s<=.5)return b-(1-2*s)*b*(1-b);
      const double d=b<=.25?((16*b-12)*b+4)*b:std::sqrt(b);
      return b+(2*s-1)*(d-b);
    }
    case BlendMode::difference:return std::abs(b-s);
    case BlendMode::exclusion:return b+s-2*b*s;
    default:return s;
  }
}
double lum(Rgb c) {return .3*c[0]+.59*c[1]+.11*c[2];}
Rgb clip_color(Rgb c) {
  const double l=lum(c),n=std::min({c[0],c[1],c[2]}),x=std::max({c[0],c[1],c[2]});
  for(auto& v:c) {
    if(n<0 && l-n>0)v=l+(v-l)*l/(l-n);
    if(x>1 && x-l>0)v=l+(v-l)*(1-l)/(x-l);
  }
  return c;
}
Rgb set_lum(Rgb c,double l) {const double d=l-lum(c);return clip_color({c[0]+d,c[1]+d,c[2]+d});}
double sat(Rgb c) {return std::max({c[0],c[1],c[2]})-std::min({c[0],c[1],c[2]});}
Rgb set_sat(Rgb c,double s) {
  std::array<std::size_t,3> order{0,1,2};std::ranges::sort(order,{},[&](std::size_t i){return c[i];});
  Rgb out{};const double range=c[order[2]]-c[order[0]];
  if(range>0) {out[order[1]]=(c[order[1]]-c[order[0]])*s/range;out[order[2]]=s;}
  return out;
}
Rgb blend(BlendMode mode,Rgb b,Rgb s) {
  switch(mode) {
    case BlendMode::hue:return set_lum(set_sat(s,sat(b)),lum(b));
    case BlendMode::saturation:return set_lum(set_sat(b,sat(s)),lum(b));
    case BlendMode::color:return set_lum(s,lum(b));
    case BlendMode::luminosity:return set_lum(b,lum(s));
    default:return {separable(mode,b[0],s[0]),separable(mode,b[1],s[1]),separable(mode,b[2],s[2])};
  }
}
} // namespace
std::optional<int> lottie_blend_code(BlendMode mode) {
  switch(mode) {
    case BlendMode::multiply:return 1;
    case BlendMode::screen:return 2;
    case BlendMode::overlay:return 3;
    case BlendMode::darken:return 4;
    case BlendMode::lighten:return 5;
    case BlendMode::color_dodge:return 6;
    case BlendMode::color_burn:return 7;
    case BlendMode::hard_light:return 8;
    case BlendMode::soft_light:return 9;
    case BlendMode::difference:return 10;
    case BlendMode::exclusion:return 11;
    case BlendMode::hue:return 12;
    case BlendMode::saturation:return 13;
    case BlendMode::color:return 14;
    case BlendMode::luminosity:return 15;
    default:return std::nullopt;
  }
}
double alpha_blend_error(Color source,double alpha,Color backdrop) {
  const auto s=rgb(source),b=rgb(backdrop),ls=linear(s),lb=linear(b);
  Rgb player{},vecto{};
  for(std::size_t i=0;i<3;++i) {player[i]=alpha*s[i]+(1-alpha)*b[i];vecto[i]=alpha*ls[i]+(1-alpha)*lb[i];}
  return difference(player,encoded(vecto));
}
double soft_alpha_error(Color source,Color backdrop) {
  double error{};
  for(int i=1;i<64;++i)error=std::max(error,alpha_blend_error(source,i/64.,backdrop));
  return error;
}
double blend_mode_error(BlendMode mode,Color source,Color backdrop) {
  const auto s=rgb(source),b=rgb(backdrop);
  return difference(blend(mode,b,s),encoded(blend(mode,linear(b),linear(s))));
}
// Object/group opacity and Gaussian Blur radius tracks. Qualification happens after
// evaluation (convert_opacity / qualify_appearance), which blocks what cannot map.
void prepare_compositing(Planner& plan,OutputSnapshot& snapshot) {
  std::vector<AnimationSample> neutral;std::vector<Uuid> changed;
  for(const auto& track:plan.document.base_animation_tracks()) {
    check(plan.stop);if(!track.enabled || track.keys.empty() || plan.accepted_tracks.contains(track.id.text()))continue;
    AnimationValue value;
    if(track.property==kNodeOpacity) {
      const auto* object=plan.document.object_of(track.owner);
      if(!object || !plan.dependencies.contains(track.owner.text()))continue;
      if(plan.document.find_group(track.owner)==nullptr && plan.document.find_generate_modifier(track.owner))continue;
      try {plan.node_opacities.emplace(track.owner.text(),motion_property(plan,&track,object->opacity,100));}
      catch(const std::exception& error) {check(plan.stop);plan.block(track.owner,error.what());continue;}
      value=.5; // Evaluate one isolated translucent pose; the keyed opacity replaces it.
    } else {
      auto field=std::string_view(track.property);
      const auto* effect=effect_animation_target(plan.document,track.owner,field);
      if(!effect || field!="blur_radius" || effect->type!=EffectType::gaussian_blur)continue;
      bool used{};
      for(const auto& owner:animation_affected_owners(plan.document,track.owner))used|=plan.dependencies.contains(owner.text());
      if(!used)continue;
      try {
        // Vecto blurs in owner-local units, as players blur in layer space: Blurriness = radius / 0.3.
        auto blurriness=motion_property(plan,&track,effect->blur_radius,1/lottie_blur_sigma);
        if(!(blurriness.range.low>=0) || !std::isfinite(blurriness.range.high))
          throw std::runtime_error("Animated blur radius needs a finite nonnegative curve envelope.");
        value=blurriness.range.high*lottie_blur_sigma; // Widest pose: conservative bounds for every frame.
        plan.blur_radii.emplace(effect->id.text(),std::move(blurriness));
      } catch(const std::exception& error) {
        check(plan.stop);for(const auto& owner:animation_affected_owners(plan.document,track.owner))
          if(plan.dependencies.contains(owner.text()))plan.block(owner,error.what());
        continue;
      }
    }
    plan.accepted_tracks.insert(track.id.text());changed.push_back(track.owner);
    (void)snapshot.document.set_animation_track_enabled(track.id,false);
    neutral.push_back({track.id,track.owner,track.property,std::move(value)});
  }
  if(!neutral.empty())apply_animation_samples(snapshot.document,neutral,snapshot.source_revision+1,changed);
}
std::string blur_effect_json(const MotionProperty& blurriness) {
  return "{\"ty\":29,\"nm\":\"Gaussian Blur\",\"np\":5,\"mn\":\"ADBE Gaussian Blur 2\",\"ix\":1,\"en\":1,\"ef\":["
      "{\"ty\":0,\"nm\":\"Blurriness\",\"mn\":\"ADBE Gaussian Blur 2-0001\",\"ix\":1,\"v\":"+blurriness.json+"},"
      "{\"ty\":7,\"nm\":\"Blur Dimensions\",\"mn\":\"ADBE Gaussian Blur 2-0002\",\"ix\":2,\"v\":{\"a\":0,\"k\":1}},"
      "{\"ty\":7,\"nm\":\"Repeat Edge Pixels\",\"mn\":\"ADBE Gaussian Blur 2-0003\",\"ix\":3,\"v\":{\"a\":0,\"k\":0}}]}";
}
} // namespace vecto::application::lottie_detail
