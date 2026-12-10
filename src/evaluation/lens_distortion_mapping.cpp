#include "vecto/core/lens_distortion_mapping.hpp"
#include "vecto/core/lens_model.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {
struct Sample { Point point; double xx, xy, yx, yy; };
Sample optical(const LensDistortionSettings& s, Point p) {
  double g = 1, h = 0;
  const double r2 = p.x*p.x + p.y*p.y;
  if (s.model == LensModel::fisheye) {
    const double a = s.fov*std::numbers::pi/360., t = std::tan(a);
    const bool solid = s.projection == LensProjection::equisolid;
    const double norm = solid ? 2*std::sin(a/2) : a;
    if (r2 < 1.e-12) { g = t/norm; h = -(solid ? .75 : 2./3.)*t*t*t/norm; }
    else {
      const double r = std::sqrt(r2), theta = std::atan(r*t);
      g = (solid ? 2*std::sin(theta/2) : theta)/(norm*r);
      h = ((solid ? std::cos(theta/2) : 1)*t/(norm*(1+r2*t*t))-g)/r2;
    }
  }
  // The value is the shared lens equation (lens_model.hpp): the projection at the field-of-view
  // normalisation, then the Brown–Conrady terms; the Jacobian below differentiates the same terms.
  Point v{p.x*g, p.y*g};
  if (s.model == LensModel::fisheye) {
    const double a = s.fov*std::numbers::pi/360., t = std::tan(a);
    const bool solid = s.projection == LensProjection::equisolid;
    const double norm = solid ? 2*std::sin(a/2) : a;
    lens_project(solid ? LensModelKind::fisheye_equisolid : LensModelKind::fisheye_equidistant, p.x*t, p.y*t, v.x, v.y);
    v = {v.x/norm, v.y/norm};
  }
  const double v2 = v.x*v.x + v.y*v.y;
  Point brown{};
  lens_brown_conrady(s.k1, s.k2, s.k3, s.p1, s.p2, v.x, v.y, brown.x, brown.y);
  const double radial = 1+v2*(s.k1+v2*(s.k2+v2*s.k3));
  const double d = 2*(s.k1+v2*(2*s.k2+3*v2*s.k3));
  const double a = radial+d*v.x*v.x+2*s.p1*v.y+6*s.p2*v.x;
  const double b = d*v.x*v.y+2*s.p1*v.x+2*s.p2*v.y;
  const double c = radial+d*v.y*v.y+6*s.p1*v.y+2*s.p2*v.x;
  const double fx = g+h*p.x*p.x, fy = g+h*p.y*p.y, fxy = h*p.x*p.y;
  const double scale = s.output_scale*s.influence, identity = 1-s.influence;
  return {{identity*p.x+scale*brown.x, identity*p.y+scale*brown.y},
      identity+scale*(a*fx+b*fxy), scale*(a*fxy+b*fy),
      scale*(b*fx+c*fxy), identity+scale*(b*fxy+c*fy)};
}
bool regular(const Sample& s) {
  return std::isfinite(s.point.x) && std::isfinite(s.point.y) && s.xx > 0 && s.yy > 0 &&
      s.xx*s.yy-s.xy*s.yx > 1.e-10;
}
double distance(Point a, Point b) { return std::hypot(a.x-b.x, a.y-b.y); }
struct Frame {
  Point center; double unit, squeeze, cosine, sine;
  Point normalize(Point p) const {
    const double x = (p.x-center.x)/unit, y = (p.y-center.y)/unit;
    return {(cosine*x+sine*y)/squeeze, (-sine*x+cosine*y)*squeeze};
  }
  Point restore(Point p) const {
    p.x *= squeeze; p.y /= squeeze;
    return {center.x+unit*(cosine*p.x-sine*p.y), center.y+unit*(sine*p.x+cosine*p.y)};
  }
};
Frame frame(const LensDistortionSettings& s, Rect r) {
  const double angle = s.axis_angle*std::numbers::pi/180.;
  return {{r.x+r.width/2+s.center_x, r.y+r.height/2+s.center_y},
      std::max(1.e-6, std::min(r.width, r.height)*.5*s.lens_scale),
      std::sqrt(s.squeeze), std::cos(angle), std::sin(angle)};
}
bool neutral(const LensDistortionSettings& s) {
  return s.influence == 0 || (s.model == LensModel::polynomial && s.k1 == 0 && s.k2 == 0 &&
      s.k3 == 0 && s.p1 == 0 && s.p2 == 0 && s.output_scale == 1);
}
// Enclose the complete coefficient range, including Field values between its
// endpoints. Outward rounding prevents interval arithmetic shrinking a bound.
struct Range {
  double lo{}, hi{};
  Range() = default;
  Range(double value) : lo(value), hi(value) {}
  Range(double low,double high) : lo(low), hi(high) {}
};
Range enclosure(double low,double high) {
  constexpr double infinity=std::numeric_limits<double>::infinity();
  return {std::nextafter(low,-infinity),std::nextafter(high,infinity)};
}
Range operator+(Range a,Range b) { return enclosure(a.lo+b.lo,a.hi+b.hi); }
Range operator-(Range a,Range b) { return enclosure(a.lo-b.hi,a.hi-b.lo); }
Range operator*(Range a,Range b) {
  const std::array values{a.lo*b.lo,a.lo*b.hi,a.hi*b.lo,a.hi*b.hi};
  const auto [low,high]=std::minmax_element(values.begin(),values.end());return enclosure(*low,*high);
}
Range square(Range a) {
  return enclosure(a.lo<=0 && a.hi>=0?0:std::min(a.lo*a.lo,a.hi*a.hi),std::max(a.lo*a.lo,a.hi*a.hi));
}
struct Box { Range x,y; };
Box normalize(const Frame& f,Rect r) {
  const Range x=Range{r.x,r.x+r.width}-f.center.x,y=Range{r.y,r.y+r.height}-f.center.y;
  return {(f.cosine*x+f.sine*y)*(1/(f.unit*f.squeeze)),
      (-f.sine*x+f.cosine*y)*(f.squeeze/f.unit)};
}
Rect restore(const Frame& f,Box p) {
  const auto x=p.x*f.squeeze,y=p.y*(1/f.squeeze);
  const auto a=f.center.x+f.unit*(f.cosine*x-f.sine*y),b=f.center.y+f.unit*(f.sine*x+f.cosine*y);
  return {a.lo,b.lo,a.hi-a.lo,b.hi-b.lo};
}
struct Coefficients {
  Range k1,k2,k3,p1,p2,influence;
};
Coefficients coefficients(const EvaluatedEffect& effect) {
  const auto range=[&](std::string_view id,double base,double low,double high) -> Range {
    const auto map=std::ranges::find(effect.parameter_maps,id,&EvaluatedEffect::ParameterMap::property);
    if (map==effect.parameter_maps.end()) return base;
    return {std::clamp(map->support_minimum,low,high),std::clamp(map->support_maximum,low,high)};
  };
  const auto& s=effect.lens_distortion;
  return {range("lens_distortion.k1",s.k1,-1,1),range("lens_distortion.k2",s.k2,-1,1),
      range("lens_distortion.k3",s.k3,-1,1),range("lens_distortion.p1",s.p1,-1,1),
      range("lens_distortion.p2",s.p2,-1,1),range("lens_distortion.influence",s.influence,0,1)};
}
struct RangeSample { Box point; bool possibly_regular; };
RangeSample optical_range(const LensDistortionSettings& s,const Coefficients& c,Box p) {
  auto x=p.x,y=p.y;
  if (s.model==LensModel::fisheye) {
    const auto r2=square(x)+square(y);const double a=s.fov*std::numbers::pi/360.,t=std::tan(a);
    const bool solid=s.projection==LensProjection::equisolid;const double norm=solid?2*std::sin(a/2):a;
    const auto gain=[&](double r) {return r<1.e-12?t/norm:(solid?2*std::sin(std::atan(r*t)/2):std::atan(r*t))/(norm*r);};
    const auto g=enclosure(gain(std::sqrt(std::max(0.,r2.hi))),gain(std::sqrt(std::max(0.,r2.lo))));
    x=x*g;y=y*g;
  }
  const auto r2=square(x)+square(y),radial=1+r2*(c.k1+r2*(c.k2+r2*c.k3));
  const auto weight=s.output_scale*c.influence,identity=1-c.influence;
  const Box q{identity*p.x+weight*(x*radial+2*c.p1*x*y+c.p2*(r2+2*square(x))),
      identity*p.y+weight*(y*radial+c.p1*(r2+2*square(y))+2*c.p2*x*y)};
  bool regular=true;
  if (s.model==LensModel::polynomial) {
    const auto d=2*(c.k1+r2*(2*c.k2+3*r2*c.k3));
    const auto xx=identity+weight*(radial+d*square(x)+2*c.p1*y+6*c.p2*x);
    const auto yy=identity+weight*(radial+d*square(y)+6*c.p1*y+2*c.p2*x);
    const auto xy=weight*(d*x*y+2*c.p1*x+2*c.p2*y);
    regular=xx.hi>0 && yy.hi>0 && (xx*yy-square(xy)).hi>1.e-10;
  }
  return {q,regular};
}
Rect clipped(Rect a,Rect b) {
  const double x=std::max(a.x,b.x),y=std::max(a.y,b.y);
  return {x,y,std::max(0.,std::min(a.x+a.width,b.x+b.width)-x),std::max(0.,std::min(a.y+a.height,b.y+b.height)-y)};
}
bool contains(Rect outer,Rect inner) {
  return inner.x>=outer.x && inner.y>=outer.y && inner.x+inner.width<=outer.x+outer.width && inner.y+inner.height<=outer.y+outer.height;
}
}
std::optional<Point> lens_distortion_map(const LensDistortionSettings& s, Point p, bool invert) noexcept {
  if (neutral(s)) return p;
  if (!invert) { const auto result = optical(s, p); return regular(result) ? std::optional{result.point} : std::nullopt; }
  Point x{};
  const double tolerance = 1.e-10*(1+std::hypot(p.x,p.y));
  for (int iteration = 0; iteration < 32; ++iteration) {
    const auto v = optical(s,x); if (!regular(v)) return {};
    const Point error{v.point.x-p.x,v.point.y-p.y};
    const double residual = std::hypot(error.x,error.y);
    if (residual < tolerance) return x;
    const double determinant = v.xx*v.yy-v.xy*v.yx;
    Point step{(v.yy*error.x-v.xy*error.y)/determinant, (v.xx*error.y-v.yx*error.x)/determinant};
    const double damp = std::min(1., std::max(1.,std::hypot(x.x,x.y)*.5)/std::hypot(step.x,step.y));
    step.x *= damp; step.y *= damp;
    bool accepted = false;
    for (int backtrack = 0; backtrack < 12; ++backtrack) {
      const Point candidate{x.x-step.x,x.y-step.y}; const auto next = optical(s,candidate);
      if (regular(next) && distance(next.point,p) < residual) { x = candidate; accepted = true; break; }
      step.x *= .5; step.y *= .5;
    }
    if (!accepted) return {};
  }
  return {};
}
std::optional<Point> lens_distortion_project(const LensDistortionSettings& s, Rect reference, Point source) noexcept {
  if (neutral(s)) return source;
  const auto f = frame(s,reference);
  const auto p = lens_distortion_map(s,f.normalize(source),s.direction == LensDirection::correct);
  return p ? std::optional{f.restore(*p)} : std::nullopt;
}
Rect lens_distortion_output_limit(const LensDistortionSettings& s,Rect source) noexcept {
  if (s.bounds==LensBounds::crop) return source;
  return {source.x-source.width*(s.max_expansion-1)/2,source.y-source.height*(s.max_expansion-1)/2,
      source.width*s.max_expansion,source.height*s.max_expansion};
}
Rect lens_distortion_effect_bounds(Rect input, const EvaluatedEffect& effect, AffineTransform matrix) noexcept {
  const auto& settings=effect.lens_distortion;
  if (settings.bounds == LensBounds::crop) return input;
  const auto to_owner = inverse(matrix); if (!to_owner) return input;
  const Rect source = effect.lens_source_bounds.empty() ? transformed_bounds(input,*to_owner) : effect.lens_source_bounds;
  const Rect reference = effect.lens_reference_bounds.empty() ? source : effect.lens_reference_bounds;
  const auto c=coefficients(effect);
  const auto zero=[](Range r) {return r.lo==0 && r.hi==0;};
  if (zero(c.influence) || (settings.model==LensModel::polynomial && settings.output_scale==1 &&
      zero(c.k1) && zero(c.k2) && zero(c.k3) && zero(c.p1) && zero(c.p2))) return input;
  const auto f=frame(settings,reference);const auto limit=lens_distortion_output_limit(settings,source);
  Rect output=source;
  if (settings.direction==LensDirection::distort) {
    output=united(output,clipped(restore(f,optical_range(settings,c,normalize(f,source)).point),limit));
  } else {
    // Bound the inverse image by rejecting output cells only when their entire
    // forward interval misses the source or is nonregular. Unresolved cells are
    // retained, including on budget exhaustion, so quality affects tightness only.
    int remaining=4096;const double tolerance=std::max(source.width,source.height)/512;
    const auto visit=[&](auto&& self,Rect cell,int depth) -> void {
      if (contains(source,cell)) return;
      if (--remaining<=0) { output=united(output,cell);return; }
      const auto sample=optical_range(settings,c,normalize(f,cell));
      if (!sample.possibly_regular) return;
      const auto mapped=restore(f,sample.point);
      if (clipped(mapped,source).empty()) return;
      if (depth>=22 || std::max(cell.width,cell.height)<=tolerance || contains(source,mapped)) {
        output=united(output,cell);return;
      }
      if (cell.width>=cell.height) {
        cell.width/=2;self(self,cell,depth+1);cell.x+=cell.width;self(self,cell,depth+1);
      } else {
        cell.height/=2;self(self,cell,depth+1);cell.y+=cell.height;self(self,cell,depth+1);
      }
    };
    visit(visit,limit,0);
  }
  // Cover floating-point shader evaluation and filtering without exceeding the
  // explicit finite domain used by the GPU.
  output=clipped(padded(output,std::max(1.e-5,std::max(source.width,source.height)*1.e-5)),limit);
  return united(input,transformed_bounds(output,matrix));
}
} // namespace vecto::core
