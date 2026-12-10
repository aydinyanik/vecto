#include "fit_curve_envelope.hpp"
#include "vecto/geometry/pencil_fit.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/geometry/path_gradient.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core::fit_detail {
namespace {
using geometry::point_math::cubic_point;
constexpr std::size_t maximum_samples=8192,maximum_spans=1024,maximum_patches=4096;
double wrap(double t) noexcept { return t-std::floor(t); }
Point at(const Cubic& c,double t) noexcept { return cubic_point(c[0],c[1],c[2],c[3],t); }
Point derivative(const Cubic& c,double t) noexcept {
  return geometry::point_math::cubic_derivative(c[0],c[1],c[2],c[3],t);
}
Point quadratic_at(const std::array<Point,3>& c,double t) noexcept {
  if(t==0)return c[0];
  if(t==1)return c[2];
  return lerp(lerp(c[0],c[1],t),lerp(c[1],c[2],t),t);
}
std::array<Point,3> restrict_quadratic(const std::array<Point,3>& c,double a,double b) noexcept {
  return {quadratic_at(c,a),lerp(lerp(c[0],c[1],a),lerp(c[1],c[2],a),b),quadratic_at(c,b)};
}
// Endpoint Hermite data of a cubic is an exact restriction, including reversal.
// Evaluate both jets on the same polynomial, never just inside the interval.
Cubic restrict_cubic(const Cubic& c,double start,double end) noexcept {
  const auto p=at(c,start),q=at(c,end);const double h=(end-start)/3;
  return {p,add(p,mul(derivative(c,start),h)),sub(q,mul(derivative(c,end),h)),q};
}
bool flatten(const Cubic& c,double tolerance,std::vector<Point>& out,int depth=0) {
  const auto d=sub(c[3],c[0]);const double d2=dot(d,d);
  double error{};
  for(unsigned i=1;i<3;++i)error=std::max(error,length(sub(c[i],lerp(c[0],c[3],d2>0?std::clamp(dot(sub(c[i],c[0]),d)/d2,0.,1.):0))));
  if(error<=tolerance||depth==20) {
    // The repeated closing point is not an additional input sample.
    if(out.size()>=maximum_samples+(c[3]==out.front()?1U:0U))return false;
    out.push_back(c[3]);return true;
  }
  return flatten(cubic_interval(c,0,.5),tolerance,out,depth+1)&&flatten(cubic_interval(c,.5,1),tolerance,out,depth+1);
}
bool simple(const std::vector<Point>& ring,double scale) {
  const double epsilon=1e-12*scale*scale;
  for(std::size_t i=0;i<ring.size();++i)for(std::size_t j=i+2;j<ring.size();++j) {
    if(i==0&&j+1==ring.size())continue;
    const auto a=ring[i],b=ring[(i+1)%ring.size()],c=ring[j],d=ring[(j+1)%ring.size()];
    if(std::max(a.x,b.x)<std::min(c.x,d.x)||std::max(c.x,d.x)<std::min(a.x,b.x)||
       std::max(a.y,b.y)<std::min(c.y,d.y)||std::max(c.y,d.y)<std::min(a.y,b.y))continue;
    const double ac=cross(sub(b,a),sub(c,a)),ad=cross(sub(b,a),sub(d,a));
    const double ca=cross(sub(d,c),sub(a,c)),cb=cross(sub(d,c),sub(b,c));
    if(((ac<=epsilon&&ad>=-epsilon)||(ad<=epsilon&&ac>=-epsilon))&&
       ((ca<=epsilon&&cb>=-epsilon)||(cb<=epsilon&&ca>=-epsilon)))return false;
  }
  return true;
}
// Locate the upper boundary's midpoint independently of the first authored
// anchor. Horizontal extrema include the middle of flat top edges.
double top_middle(const geometry::ArcLengthTable& table,double center_x) {
  Point best{0,std::numeric_limits<double>::infinity()};double distance{};
  const auto consider=[&](std::size_t segment,double t) {
    const auto& source=table.contours.front().segments[segment];const auto& c=source.cubic;
    const auto p=source.kind==geometry::ArcLengthSegmentKind::line ? lerp(c[0],c[3],t) : at(c,t);
    if(p.y<best.y-1e-9||(std::abs(p.y-best.y)<=1e-9&&std::abs(p.x-center_x)<std::abs(best.x-center_x))) {
      best=p;distance=geometry::normalized_length_at_parameter(table,0,segment,t);
    }
  };
  const auto& segments=table.contours.front().segments;
  for(std::size_t i=0;i<segments.size();++i) {
    const auto& c=segments[i].cubic;consider(i,0);consider(i,1);
    const double a=-c[0].y+3*c[1].y-3*c[2].y+c[3].y,b=2*(c[0].y-2*c[1].y+c[2].y),d=c[1].y-c[0].y;
    if(std::abs(a)<1e-14) {
      if(std::abs(b)>1e-14) {const double t=-d/b;if(t>0&&t<1)consider(i,t);}
      else if(std::abs(d)<1e-14&&c[3].x!=c[0].x)consider(i,std::clamp((center_x-c[0].x)/(c[3].x-c[0].x),0.,1.));
    } else if(const double discriminant=b*b-4*a*d;discriminant>=0) {
      for(const double t:{(-b-std::sqrt(discriminant))/(2*a),(-b+std::sqrt(discriminant))/(2*a)})if(t>0&&t<1)consider(i,t);
    }
  }
  return distance;
}
double cubic_area(const Cubic& c,Point origin) noexcept {
  // Integral of cross(B(t), B'(t))/2. Bernstein products integrate exactly;
  // translating to one boundary point avoids cancellation far from the origin.
  constexpr std::array<double,4> choose3{1,3,3,1};
  constexpr std::array<double,3> choose2{1,2,1};
  constexpr std::array<double,6> choose5{1,5,10,10,5,1};
  double result{};
  for(unsigned i=0;i<4;++i)for(unsigned j=0;j<3;++j)
    result+=cross(sub(c[i],origin),sub(c[j+1],c[j]))*choose3[i]*choose2[j]/(4*choose5[i+j]);
  return result;
}
template<class Spans,class Curve>
double boundary_geometry(const Spans& spans,Curve curve,Rect& bounds) {
  double area{},compensation{};bool first=true;const auto origin=curve(spans.front())[0];
  bounds={};
  for(const auto& span:spans) {
    const auto& c=curve(span);geometry::point_math::include_cubic_extrema(bounds,first,c);
    const double value=cubic_area(c,origin)-compensation,next=area+value;
    compensation=(next-area)-value;area=next;
  }
  return area;
}
struct PeriodicBuilder {
  const geometry::ArcLengthTable& table;
  double direction,tolerance;
  std::vector<BoundarySpan>& spans;
  bool polyline{};
  struct Vertex { double phase{};Point point,incoming,outgoing;bool corner{}; };
  std::vector<Vertex> vertices;
  Point segment_direction(std::size_t index) const {
    const auto& segments=table.contours.front().segments;
    const auto& c=segments[index%segments.size()].cubic;
    const auto d=sub(c[3],c[0]);const double size=length(d);
    return size>0?mul(d,1/size):Point{};
  }
  Vertex vertex(std::size_t index) const {
    const auto count=table.contours.front().segments.size(),previous=(index+count-1)%count;
    geometry::PathCoordinate a,b;
    a.segment=previous;a.parameter=1;b.segment=index;b.parameter=0;
    auto incoming=polyline?segment_direction(previous):geometry::path_tangent_at(table,a);
    auto outgoing=polyline?segment_direction(index):geometry::path_tangent_at(table,b);
    bool corner=dot(incoming,outgoing)<(polyline?.9:1-1e-8)*length(incoming)*length(outgoing);
    if(!corner) {
      const auto sum=add(incoming,outgoing);const double size=length(sum);
      if(size>0) {
        const auto smooth=mul(sum,1/size);
        // A polygon vertex is not a sampling artifact when smoothing its two
        // adjacent line handles already exceeds the canonical error budget.
        const auto& segments=table.contours.front().segments;
        if(polyline&&std::min(segments[previous].length,segments[index].length)*
            std::max(length(sub(smooth,incoming)),length(sub(smooth,outgoing)))/3>tolerance)corner=true;
        else incoming=outgoing=smooth;
      }
    }
    if(direction<0) {std::swap(incoming,outgoing);incoming=mul(incoming,-1);outgoing=mul(outgoing,-1);}
    const auto& segment=table.contours.front().segments[index];
    return {wrap(direction*segment.cumulative/table.contours.front().length),segment.cubic[0],incoming,outgoing,corner};
  }
  const Vertex* vertex_at(double t) const {
    const double phase=wrap(t);
    const auto found=std::lower_bound(vertices.begin(),vertices.end(),phase,[](const auto& v,double s){return v.phase<s;});
    return found!=vertices.end()&&found->phase==phase?&*found:nullptr;
  }
  Point point(double t) const {
    if(const auto* v=vertex_at(t))return v->point;
    return geometry::path_coordinate_at(table,0,wrap(direction*t)).point;
  }
  Point tangent(double t,double toward) const {
    if(const auto* v=vertex_at(t))return mul(toward>t?v->outgoing:v->incoming,table.contours.front().length);
    const auto value=geometry::path_tangent_at(table,0,wrap(direction*t));
    return mul(value,direction*table.contours.front().length);
  }
  bool fit(double a,double b,BoundarySpan& result) const {
    const auto p=point(a),q=point(b);const double size=b-a;
    const auto da=tangent(a,b),db=tangent(b,a);
    const Cubic c{p,add(p,mul(da,size/3)),sub(q,mul(db,size/3)),q};
    double error{};for(double t:{.125,.25,.5,.75,.875})error=std::max(error,length(sub(at(c,t),point(std::lerp(a,b,t)))));
    if(error<=tolerance) {
      // On each original line the residual is a cubic. Its control hull bounds
      // the entire error, including tiny segments that sparse samples miss.
      double previous=a;auto next=std::upper_bound(vertices.begin(),vertices.end(),a,[](double s,const auto& v){return s<v.phase;});
      while(previous<b&&error<=tolerance) {
        const double end=next==vertices.end()?b:std::min(b,(next++)->phase);
        if(end<=previous)continue;
        if(polyline) {
          const auto piece=cubic_interval(c,(previous-a)/size,(end-a)/size);
          const auto start_point=point(previous),end_point=point(end);
          for(unsigned i=0;i<4;++i)error=std::max(error,length(sub(piece[i],lerp(start_point,end_point,i/3.))));
        } else for(unsigned i=0;i<=8;++i) {
          const double t=std::lerp(previous,end,i/8.);
          error=std::max(error,length(sub(at(c,(t-a)/size),point(t))));
        }
        previous=end;
      }
    }
    if(!(error<=tolerance))return false;
    result={a,b,c,c,{da,sub(mul(sub(q,p),3/size),add(da,db)),db}};return true;
  }
  bool append(double a,double b,int depth=0) {
    BoundarySpan candidate;
    if(fit(a,b,candidate)&&spans.size()<maximum_spans) {spans.push_back(candidate);return true;}
    if(depth==18||spans.size()>=maximum_spans) {
      return false;
    }
    return append(a,(a+b)*.5,depth+1)&&append((a+b)*.5,b,depth+1);
  }
  void coalesce(std::size_t first) {
    const auto count=spans.size()-first;
    if(count<2)return;
    const double end=spans.back().end;
    std::vector<BoundarySpan> compacted;compacted.reserve(count);
    // Binary refinement leaves intervals up to twice as short as necessary.
    // Extend fits through seed knots, then search between the last accepted and
    // first rejected endpoint. Every candidate is checked against the original
    // arc-length table, including all original line/cubic intervals it crosses.
    for(double a=spans[first].start;a<end;a=compacted.back().end) {
      if(compacted.size()>=count)return;
      auto next=std::upper_bound(spans.begin()+static_cast<std::ptrdiff_t>(first),spans.end(),a,
          [](double t,const auto& span){return t<span.end;});
      if(next==spans.end())return;
      BoundarySpan best;
      if(!fit(a,next->end,best))return;
      for(++next;next!=spans.end();++next) {
        BoundarySpan candidate;
        if(fit(a,next->end,candidate)) {best=candidate;continue;}
        double upper=next->end;
        for(unsigned refinement=0;refinement<6;++refinement) {
          const double middle=(best.end+upper)*.5;
          if(middle==best.end||middle==upper)break;
          if(fit(a,middle,candidate))best=candidate;
          else upper=middle;
        }
        break;
      }
      compacted.push_back(best);
    }
    // Commit only a complete, smaller corner-to-corner cover. No untested
    // endpoint is accepted; an unfit tail leaves the validated seeds intact.
    if(compacted.size()>=count)return;
    std::copy(compacted.begin(),compacted.end(),spans.begin()+static_cast<std::ptrdiff_t>(first));
    spans.resize(first+compacted.size());
  }
  bool build() {
    std::vector<double> breaks{0,1};
    const auto& segments=table.contours.front().segments;
    polyline=std::ranges::all_of(segments,[](const auto& s){return s.kind==geometry::ArcLengthSegmentKind::line;});
    for(std::size_t i=0;i<segments.size();++i) {
      vertices.push_back(vertex(i));
      if(vertices.back().corner&&vertices.back().phase>0)breaks.push_back(vertices.back().phase);
    }
    std::ranges::sort(vertices,{},&Vertex::phase);
    std::ranges::sort(breaks);
    breaks.erase(std::unique(breaks.begin(),breaks.end()),breaks.end());
    for(std::size_t i=1;i<breaks.size();++i) {
      const auto first=spans.size();
      if(!append(breaks[i-1],breaks[i]))return false;
      coalesce(first);
    }
    return true;
  }
};
bool sample_ring(const geometry::ArcLengthTable& table,double tolerance,std::vector<Point>& ring) {
  ring.clear();ring.push_back(table.contours.front().segments.front().cubic[0]);
  for(const auto& segment:table.contours.front().segments)if(!flatten(segment.cubic,tolerance*.25,ring))return false;
  if(ring.size()>1&&length(sub(ring.front(),ring.back()))<tolerance*.01)ring.pop_back();
  return ring.size()>=3&&ring.size()<=maximum_samples;
}
std::shared_ptr<const PreparedBoundary> prepare_boundary(std::shared_ptr<const CanonicalPath> boundary,double tolerance,double smoothing) {
  auto result=std::make_shared<PreparedBoundary>();auto& p=*result;
  p.boundary=std::move(boundary);p.tolerance=tolerance;p.smoothing=smoothing;
  const auto fail=[&](std::string message){p.warning=std::move(message);return result;};
  if(!p.boundary)return fail("Fit to Curve needs a closed boundary and a non-empty source cage");
  if(!std::isfinite(tolerance)||tolerance<=0||!std::isfinite(smoothing)||smoothing<0)
    return fail("Fit boundary could not be represented within curve tolerance");
  const auto first_move=std::ranges::find(p.boundary->elements,PathVerb::move,&PathElement::verb);
  if(first_move==p.boundary->elements.end())return fail("Fit to Curve needs one simple closed boundary without holes");
  p.origin=first_move->points[0];CanonicalPath local;local.fill_rule=p.boundary->fill_rule;local.elements=p.boundary->elements;
  for(auto& element:local.elements)for(auto& point:element.points)point=sub(point,p.origin);
  auto table=geometry::build_arc_length_table(local,EvaluationQuality::final);
  if(table.contours.size()!=1||!table.contours.front().closed||table.contours.front().length<=tolerance||
     table.contours.front().segments.empty())
    return fail("Fit to Curve needs one simple closed boundary without holes");
  std::erase_if(table.contours.front().segments,[](const auto& segment){return segment.length<=0;});
  if(table.contours.front().segments.empty())return fail("Fit to Curve needs one simple closed boundary without holes");
  for(auto& segment:table.contours.front().segments) {
    const auto& c=segment.cubic;
    if(c[0]==c[1]&&c[2]==c[3])segment.kind=geometry::ArcLengthSegmentKind::line;
  }
  std::vector<Point> ring;
  if(!sample_ring(table,tolerance,ring))return fail("Fit boundary exceeds the curve refinement budget");
  const auto segment_curve=[](const auto& segment)->const Cubic& {return segment.cubic;};
  Rect bounds{};double area=boundary_geometry(table.contours.front().segments,segment_curve,bounds);
  if(!std::isfinite(area)||std::abs(area)<tolerance*tolerance*.5||!simple(ring,std::max(bounds.width,bounds.height)))
    return fail("Fit boundary intersects or touches itself");
  // Zero-smoothing reconstruction goes through the periodic fitter's complete
  // line-residual hull check, including its seam jets. Pencil's sample-only
  // error does not bound departure from the original canonical polyline.
  if(smoothing>0) {
    // Reuse the shared geometric fitter on evaluated samples. No fitted anchors
    // or handles are written to the referenced object.
    const auto seam=std::min_element(ring.begin(),ring.end(),[](Point a,Point b){return a.y<b.y||(a.y==b.y&&a.x<b.x);});
    std::rotate(ring.begin(),seam,ring.end());
    std::vector<geometry::PencilSample> samples;samples.reserve(ring.size());
    for(const auto point:ring)samples.push_back({point});
    auto fitted=geometry::fit_pencil_cleanup_with_error(samples,smoothing,true);
    if(!fitted)return fail("Fit boundary smoothing failed: "+fitted.error);
    auto& first_curve=fitted.cubics.front();auto& last_curve=fitted.cubics.back();
    const auto outgoing=sub(first_curve.control1,first_curve.start),incoming=sub(last_curve.end,last_curve.control2);
    const auto tangent=add(outgoing,incoming);const double magnitude=length(tangent);
    const auto seam_in=sub(ring.front(),ring.back()),seam_out=sub(ring[1],ring.front());
    if(magnitude>0&&dot(seam_in,seam_out)>=.9*length(seam_in)*length(seam_out)) {
      const auto direction=mul(tangent,1/magnitude);
      first_curve.control1=add(first_curve.start,mul(direction,length(outgoing)));
      last_curve.control2=sub(last_curve.end,mul(direction,length(incoming)));
    }
    CanonicalPath smooth;smooth.fill_rule=p.boundary->fill_rule;
    smooth.elements.push_back({PathVerb::move,{{first_curve.start}}});
    for(const auto& c:fitted.cubics)smooth.elements.push_back({PathVerb::cubic,{{c.control1,c.control2,c.end}}});
    smooth.elements.push_back({PathVerb::close,{}});
    table=geometry::build_arc_length_table(smooth,EvaluationQuality::final);
    if(table.contours.empty()||table.contours.front().segments.empty()||!sample_ring(table,tolerance,ring))
      return fail("Smoothed Fit boundary exceeds the curve refinement budget");
    area=boundary_geometry(table.contours.front().segments,segment_curve,bounds);
    if(!std::isfinite(area)||std::abs(area)<tolerance*tolerance*.5||!simple(ring,std::max(bounds.width,bounds.height)))
      return fail("Boundary Smoothing intersects the outline; reduce its amount");
  }
  const double direction=area>0?1:-1;
  p.top_phase=wrap(direction*top_middle(table,bounds.x+bounds.width*.5));
  // Explicit smoothing defines the edited target. Otherwise this is the only
  // boundary approximation: .125T plus the output refitter's .25T is below T.
  const double fit_tolerance=tolerance*.125;
  if(!PeriodicBuilder{table,direction,fit_tolerance,p.spans,false,{}}.build())
    return fail("Fit boundary could not be represented within curve tolerance");
  p.area=boundary_geometry(p.spans,[](const auto& span)->const Cubic& {return span.curve;},bounds);
  p.scale=std::max(bounds.width,bounds.height);
  if(!std::isfinite(p.area)||p.area<=0||!std::isfinite(p.scale)||p.scale<=0)
    return fail("Fit boundary intersects or touches itself");
  for(auto& span:p.spans)for(auto& point:span.curve)point=add(point,p.origin);
  return result;
}
struct BoundaryCut {
  double phase{},before_parameter{},after_parameter{};
  std::size_t before{},after{};
  Point point,incoming,outgoing;
};
// Borrows PreparedBoundary during make_envelope. Further patch subdivisions
// restrict its polynomial directly, without recovering tiny side-handle tangents.
struct SidePolynomial { const BoundarySpan* span{};double start{},end{},extent{}; };
BoundaryCut cut_at(const PreparedBoundary& prepared,double phase) {
  const auto& spans=prepared.spans;BoundaryCut cut;cut.phase=wrap(phase);
  const auto found=std::upper_bound(spans.begin(),spans.end(),cut.phase,[](double s,const auto& span){return s<span.end;});
  cut.after=found==spans.end()?spans.size()-1:static_cast<std::size_t>(found-spans.begin());
  const auto& span=spans[cut.after];
  cut.after_parameter=std::clamp((cut.phase-span.start)/(span.end-span.start),0.,1.);
  cut.before=cut.after;cut.before_parameter=cut.after_parameter;
  cut.point=at(span.local_curve,cut.after_parameter);
  cut.outgoing=quadratic_at(span.derivatives,cut.after_parameter);
  cut.incoming=cut.outgoing;
  if(cut.phase==span.start) {
    cut.before=(cut.after+spans.size()-1)%spans.size();cut.before_parameter=1;
    const auto& previous=spans[cut.before];
    cut.incoming=previous.derivatives[2];
  }
  return cut;
}
void restrict_side(const PreparedBoundary& prepared,const BoundaryCut& from,const BoundaryCut& to,double extent,
    bool reverse,std::vector<BoundarySpan>& side,std::vector<SidePolynomial>& polynomials) {
  const auto& spans=prepared.spans;std::size_t index=from.after;double a=from.after_parameter,start=0;
  for(std::size_t count=0;count<=spans.size();++count) {
    const auto& span=spans[index];const bool last=index==to.before&&to.before_parameter>=a;
    const double b=last?to.before_parameter:1;
    double phase=span.end;if(phase<=from.phase)phase+=1;
    const double end=last?1:(phase-from.phase)/extent;
    auto curve=restrict_cubic(span.local_curve,a,b);
    auto derivatives=restrict_quadratic(span.derivatives,a,b);
    for(auto& value:derivatives)value=mul(value,extent);
    // A corner shared by two sides has one evaluated point and exact one-sided
    // jets. In particular the periodic seam never gets rounded independently.
    const double h=extent*(end-start)/3;
    if(side.empty()) {curve[0]=from.point;curve[1]=add(from.point,mul(from.outgoing,h));derivatives[0]=mul(from.outgoing,extent);}
    if(last) {curve[3]=to.point;curve[2]=sub(to.point,mul(to.incoming,h));derivatives[2]=mul(to.incoming,extent);}
    auto world=curve;for(auto& point:world)point=add(point,prepared.origin);
    side.push_back({start,end,world,curve,derivatives});
    polynomials.push_back({&span,a,b,extent});
    if(last)break;
    index=(index+1)%spans.size();a=0;start=end;
  }
  if(reverse) {
    std::ranges::reverse(side);
    for(auto& span:side) {
      const double previous_start=span.start;span.start=1-span.end;span.end=1-previous_start;
      std::ranges::reverse(span.curve);std::ranges::reverse(span.local_curve);std::ranges::reverse(span.derivatives);
      for(auto& value:span.derivatives)value=mul(value,-1);
    }
    std::ranges::reverse(polynomials);
    for(auto& polynomial:polynomials) {std::swap(polynomial.start,polynomial.end);polynomial.extent=-polynomial.extent;}
  }
}
struct Section { Cubic curve;std::array<Point,3> derivatives; };
Section section(const std::vector<BoundarySpan>& side,const std::vector<SidePolynomial>& polynomials,double start,double end) {
  // Every distinct side break is in the union. A midpoint can round onto the
  // next polynomial on one-ulp intervals, whereas the half-open start cannot.
  const auto found=std::upper_bound(side.begin(),side.end(),start,[](double t,const auto& s){return t<s.end;});
  const auto index=found==side.end()?side.size()-1:static_cast<std::size_t>(found-side.begin());
  const auto& span=side[index];const auto& polynomial=polynomials[index];
  const double a=std::clamp((start-span.start)/(span.end-span.start),0.,1.),b=std::clamp((end-span.start)/(span.end-span.start),0.,1.);
  const double ta=std::lerp(polynomial.start,polynomial.end,a),tb=std::lerp(polynomial.start,polynomial.end,b);
  Section result;result.derivatives=restrict_quadratic(polynomial.span->derivatives,ta,tb);
  for(auto& value:result.derivatives)value=mul(value,polynomial.extent);
  const auto p=at(polynomial.span->local_curve,ta),q=at(polynomial.span->local_curve,tb);
  const double h=(end-start)/3;
  result.curve={p,add(p,mul(result.derivatives[0],h)),sub(q,mul(result.derivatives[2],h)),q};
  return result;
}
std::vector<double> knots(const std::vector<BoundarySpan>& a,const std::vector<BoundarySpan>& b) {
  std::vector<double> result{0,1};
  for(const auto& span:a)result.push_back(span.end);
  for(const auto& span:b)result.push_back(span.end);
  for(unsigned i=1;i<correction_spans;++i)result.push_back(static_cast<double>(i)/correction_spans);
  std::ranges::sort(result);
  result.erase(std::unique(result.begin(),result.end()),result.end());
  return result;
}
bool same_boundary(const std::shared_ptr<const CanonicalPath>& a,const std::shared_ptr<const CanonicalPath>& b) {
  return a==b||(a&&b&&a->fill_rule==b->fill_rule&&a->elements==b->elements);
}
std::size_t boundary_bytes(const CanonicalPath& boundary) noexcept {
  std::size_t result=sizeof(CanonicalPath)+boundary.elements.capacity()*sizeof(PathElement)+
      boundary.cubic_sources.capacity()*sizeof(CubicSourceSpan)+boundary.selections.capacity()*sizeof(EvaluatedSelection)+
      boundary.point_anchors.capacity()*sizeof(PointAnchorSource)+boundary.contour_sources.capacity()*sizeof(PathContourSource);
  for(const auto& selection:boundary.selections)result+=selection.selection.key.capacity()+1;
  return result;
}
} // namespace
std::shared_ptr<const Envelope> make_envelope(std::shared_ptr<const CanonicalPath> boundary,Rect cage,double offset,double tolerance,double smoothing,
    std::shared_ptr<const PreparedBoundary> prepared) {
  auto result=std::make_shared<Envelope>();auto& e=*result;e.boundary=std::move(boundary);e.cage=cage;e.offset=offset;e.tolerance=tolerance;e.smoothing=smoothing;
  const auto fail=[&](std::string message){e.warning=std::move(message);return result;};
  if(!e.boundary||cage.width<=0||cage.height<=0)return fail("Fit to Curve needs a closed boundary and a non-empty source cage");
  if(!prepared||prepared->tolerance!=tolerance||prepared->smoothing!=smoothing||!same_boundary(prepared->boundary,e.boundary))
    prepared=prepare_boundary(e.boundary,tolerance,smoothing);
  e.prepared=std::move(prepared);
  if(e.prepared->warning)return fail(*e.prepared->warning);
  const double top=cage.width/(2*(cage.width+cage.height)),side=.5-top;
  const double start=wrap(e.prepared->top_phase-top*.5+offset);
  e.cuts={start,start+top,start+.5,start+.5+top};
  const std::array<BoundaryCut,4> cuts{cut_at(*e.prepared,e.cuts[0]),cut_at(*e.prepared,e.cuts[1]),
      cut_at(*e.prepared,e.cuts[2]),cut_at(*e.prepared,e.cuts[3])};
  // Top and right follow the boundary; bottom and left run in increasing u/v.
  std::array<std::vector<SidePolynomial>,4> polynomials;
  for(std::size_t i=0;i<4;++i)restrict_side(*e.prepared,cuts[i],cuts[(i+1)%4],i%2==0?top:side,i>=2,e.sides[i],polynomials[i]);
  e.u_knots=knots(e.sides[0],e.sides[2]);e.v_knots=knots(e.sides[3],e.sides[1]);
  if((e.u_knots.size()-1)*(e.v_knots.size()-1)>maximum_patches)
    return fail("Fit boundary exceeds the envelope patch budget ("+std::to_string(e.u_knots.size()-1)+" by "+
        std::to_string(e.v_knots.size()-1)+"); increase Boundary Smoothing");
  const auto p00=e.sides[0].front().local_curve[0],p10=e.sides[0].back().local_curve[3];
  const auto p01=e.sides[2].front().local_curve[0],p11=e.sides[2].back().local_curve[3];
  e.patches.reserve((e.u_knots.size()-1)*(e.v_knots.size()-1));
  for(std::size_t y=1;y<e.v_knots.size();++y)for(std::size_t x=1;x<e.u_knots.size();++x) {
    SurfacePatch patch;patch.u0=e.u_knots[x-1];patch.u1=e.u_knots[x];patch.v0=e.v_knots[y-1];patch.v1=e.v_knots[y];
    patch.origin=e.prepared->origin;
    const auto t=section(e.sides[0],polynomials[0],patch.u0,patch.u1),b=section(e.sides[2],polynomials[2],patch.u0,patch.u1);
    const auto l=section(e.sides[3],polynomials[3],patch.v0,patch.v1),r=section(e.sides[1],polynomials[1],patch.v0,patch.v1);
    patch.controls.reserve(16);
    for(unsigned j=0;j<4;++j)for(unsigned i=0;i<4;++i) {
      const double u=std::lerp(patch.u0,patch.u1,i/3.),v=std::lerp(patch.v0,patch.v1,j/3.);
      patch.controls.push_back(sub(add(lerp(t.curve[i],b.curve[i],v),lerp(l.curve[j],r.curve[j],u)),lerp(lerp(p00,p10,u),lerp(p01,p11,u),v)));
    }
    // The Coons expression cancels to these exact boundary controls. Avoid
    // cancellation roundoff at the corners where the boundary Jacobian is zero.
    for(unsigned i=0;i<4;++i) {
      if(patch.v0==0)patch.controls[i]=t.curve[i];
      if(patch.v1==1)patch.controls[12+i]=b.curve[i];
      if(patch.u0==0)patch.controls[4*i]=l.curve[i];
      if(patch.u1==1)patch.controls[4*i+3]=r.curve[i];
    }
    // Differentiate the Coons formula before restricting, rather than divide
    // rounded position-control differences by an arbitrarily tiny cell width.
    for(unsigned j=0;j<4;++j)for(unsigned i=0;i<3;++i) {
      const double v=std::lerp(patch.v0,patch.v1,j/3.);
      patch.du_controls[j*3+i]=add(lerp(t.derivatives[i],b.derivatives[i],v),
          sub(sub(r.curve[j],l.curve[j]),lerp(sub(p10,p00),sub(p11,p01),v)));
      if(patch.v0==0&&j==0)patch.du_controls[j*3+i]=t.derivatives[i];
      if(patch.v1==1&&j==3)patch.du_controls[j*3+i]=b.derivatives[i];
    }
    for(unsigned j=0;j<3;++j)for(unsigned i=0;i<4;++i) {
      const double u=std::lerp(patch.u0,patch.u1,i/3.);
      patch.dv_controls[j*4+i]=add(lerp(l.derivatives[j],r.derivatives[j],u),
          sub(sub(b.curve[i],t.curve[i]),lerp(sub(p01,p00),sub(p11,p10),u)));
      if(patch.u0==0&&i==0)patch.dv_controls[j*4+i]=l.derivatives[j];
      if(patch.u1==1&&i==3)patch.dv_controls[j*4+i]=r.derivatives[j];
    }
    if(patch.u0==0&&patch.v0==0&&cuts[0].incoming==cuts[0].outgoing)patch.set_corner_frame(0,cuts[0].outgoing,top,-side);
    if(patch.u1==1&&patch.v0==0&&cuts[1].incoming==cuts[1].outgoing)patch.set_corner_frame(1,cuts[1].outgoing,top,side);
    if(patch.u1==1&&patch.v1==1&&cuts[2].incoming==cuts[2].outgoing)patch.set_corner_frame(2,cuts[2].outgoing,-top,side);
    if(patch.u0==0&&patch.v1==1&&cuts[3].incoming==cuts[3].outgoing)patch.set_corner_frame(3,cuts[3].outgoing,-top,-side);
    e.patches.push_back(std::move(patch));
  }
  return result;
}
std::size_t Envelope::patch_at(double u,double v) const noexcept {
  const auto axis=[](const auto& k,double t) {return std::min(k.size()-2,static_cast<std::size_t>(std::upper_bound(k.begin()+1,k.end(),t)-k.begin()-1));};
  return axis(v_knots,v)*(u_knots.size()-1)+axis(u_knots,u);
}
std::size_t Envelope::bytes() const noexcept {
  std::size_t result=sizeof(*this)+(u_knots.capacity()+v_knots.capacity())*sizeof(double)+patches.capacity()*sizeof(SurfacePatch);
  for(const auto& side:sides)result+=side.capacity()*sizeof(BoundarySpan);
  for(const auto& patch:patches)result+=patch.controls.capacity()*sizeof(Point);
  if(prepared)result+=prepared->bytes();
  if(boundary&&(!prepared||boundary!=prepared->boundary))result+=boundary_bytes(*boundary);
  if(warning)result+=warning->capacity()+1;
  return result;
}
std::size_t PreparedBoundary::bytes() const noexcept {
  std::size_t result=sizeof(*this)+spans.capacity()*sizeof(BoundarySpan);
  if(boundary)result+=boundary_bytes(*boundary);
  if(warning)result+=warning->capacity()+1;
  return result;
}
} // namespace vecto::core::fit_detail
