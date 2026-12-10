#include "lottie_internal.hpp"
#include <charconv>
#include <numbers>
#include <stdexcept>

namespace vecto::application::lottie_detail {
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Lottie analysis canceled");
}
std::string number(double value) {
  if (!std::isfinite(value)) throw std::runtime_error("Non-finite Lottie coordinate or property");
  if (value == 0) return "0";
  char text[64];
  const auto result = std::to_chars(text,text+sizeof(text),value,std::chars_format::general,15);
  if (result.ec != std::errc{}) throw std::runtime_error("Lottie number encoding failed");
  return {text,result.ptr};
}
std::string quote(std::string_view text) {
  constexpr char hex[]="0123456789abcdef";
  std::string out="\"";
  for (const unsigned char c:text) {
    if (c=='"' || c=='\\') { out+='\\'; out+=static_cast<char>(c); }
    else if(c<32) { out+="\\u00";out+=hex[c>>4];out+=hex[c&15]; }
    else out+=static_cast<char>(c);
  }
  return out+'"';
}
namespace {
std::string point(Point p) { return "["+number(p.x)+","+number(p.y)+"]"; }
Point difference(Point a, Point b) { return {a.x-b.x,a.y-b.y}; }
struct Contour {
  std::vector<Point> vertices, in, out;
  bool closed{};
  void vertex(Point p) { vertices.push_back(p);in.push_back({});out.push_back({}); }
};
}
std::string transform(Point p,Point s,double r,double opacity,bool shape,std::string_view opacity_property,
    std::string_view scale_property,std::string_view rotation_property) {
  return std::string(shape?"{\"ty\":\"tr\",":"{")+"\"p\":{\"a\":0,\"k\":"+point(p)+
      "},\"a\":{\"a\":0,\"k\":[0,0]},\"s\":"+
      (scale_property.empty()?"{\"a\":0,\"k\":"+point({s.x*100,s.y*100})+'}':std::string(scale_property))+
      ",\"r\":"+(rotation_property.empty()?"{\"a\":0,\"k\":"+number(r)+'}':std::string(rotation_property))+",\"o\":"+
      (opacity_property.empty()?"{\"a\":0,\"k\":"+number(opacity*100)+'}':std::string(opacity_property))+'}';
}
std::pair<std::string,std::string> matrix_transforms(const AffineTransform& matrix,bool shape_inner,std::string_view opacity_property) {
  // Exact signed 2D SVD retains shear/reflections without baking coordinates or
  // approximating nonuniformly scaled strokes: T * R(theta) * S * R(phi).
  const auto e=(matrix.a+matrix.d)/2, f=(matrix.a-matrix.d)/2;
  const auto g=(matrix.b+matrix.c)/2, h=(matrix.b-matrix.c)/2;
  const auto q=std::hypot(e,h), r=std::hypot(f,g);
  const auto a=std::atan2(g,f), b=std::atan2(h,e), degrees=180/std::numbers::pi;
  return {transform({matrix.tx,matrix.ty},{q+r,q-r},(a+b)*degrees/2,1,false,opacity_property),
      transform({},{1,1},(b-a)*degrees/2,1,shape_inner)};
}
ShapeData shapes(const CanonicalPath& path,std::stop_token stop) {
  std::vector<Contour> contours;
  Contour current;
  const auto flush=[&] {
    if(!current.vertices.empty()) contours.push_back(std::move(current));
    current={};
  };
  for(const auto& e:path.elements) {
    check(stop);
    if(e.verb==PathVerb::move) { flush();current.vertex(e.points[0]);continue; }
    if(current.vertices.empty()) throw std::runtime_error("Path segment without a Move");
    const auto last=current.vertices.back();
    switch(e.verb) {
      case PathVerb::move: break;
      case PathVerb::line: current.vertex(e.points[0]);break;
      case PathVerb::quadratic: {
        // Exact degree elevation; Lottie tangents are relative to their vertex.
        const auto c=e.points[0], end=e.points[1];
        current.out.back()={(c.x-last.x)*2/3,(c.y-last.y)*2/3};
        current.vertex(end);current.in.back()={(c.x-end.x)*2/3,(c.y-end.y)*2/3};break;
      }
      case PathVerb::cubic:
        current.out.back()=difference(e.points[0],last);
        current.vertex(e.points[2]);current.in.back()=difference(e.points[1],e.points[2]);break;
      case PathVerb::close:
        current.closed=true;
        if(current.vertices.size()>1 && current.vertices.front()==current.vertices.back()) {
          current.in.front()=current.in.back();current.vertices.pop_back();
          current.in.pop_back();current.out.pop_back();
        }
        flush();break;
    }
  }
  flush();ShapeData result;
  for(const auto& c:contours) {
    check(stop);
    const auto array=[&](const auto& points) {
      std::string text="[";
      for(auto p:points) { check(stop);if(text.size()>1)text+=',';text+=point(p); }
      return text+"]";
    };
    if(!result.json.empty())result.json+=',';
    result.json+="{\"ty\":\"sh\",\"ks\":{\"a\":0,\"k\":{\"v\":"+array(c.vertices)+
        ",\"i\":"+array(c.in)+",\"o\":"+array(c.out)+",\"c\":"+(c.closed?"true":"false")+"}}}";
    ++result.paths;
    if(result.json.size()>max_json_bytes)throw std::runtime_error("Lottie geometry exceeds the 64 MiB candidate budget");
  }
  return result;
}
std::string paint(const EvaluatedAppearanceEntry& entry,LottieCandidate& result,FillRule rule,const MotionProperty* animated,const MotionProperty* width,const GradientPaint* gradient,const MotionProperty* opacity) {
  const auto c=animated||gradient?color_in_space(entry.color,ColorSpace::srgb):lottie_srgb(entry.color,result);
  const bool stroke=entry.kind==AppearanceEntryKind::stroke;
  const auto color=animated?animated->json:"{\"a\":0,\"k\":["+
      number(c.red)+","+number(c.green)+","+number(c.blue)+
      ",1]}";
  std::string out=std::string("{\"ty\":\"")+(gradient?(stroke?"gs":"gf"):stroke?"st":"fl")+"\","+
      (gradient?gradient->json:"\"c\":"+color)+
      ",\"o\":"+(opacity?opacity->json:"{\"a\":0,\"k\":"+number(gradient?gradient->opacity*100:animated?100:entry.opacity*c.alpha*100)+"}");
  if(stroke) {
    out+=",\"w\":"+(width?width->json:"{\"a\":0,\"k\":"+number(entry.stroke_width)+'}')+",\"lc\":"+
        std::to_string(static_cast<int>(entry.stroke_cap)+1)+",\"lj\":"+
        std::to_string(static_cast<int>(entry.stroke_join)+1)+",\"ml\":"+number(entry.miter_limit);
    if(!entry.dash_pattern.empty()) {
      out+=",\"d\":[";
      // SVG/Skia repeat odd dash lists. Lottie requires explicit dash/gap pairs.
      const auto count=entry.dash_pattern.size()*(entry.dash_pattern.size()%2?2:1);
      for(std::size_t i=0;i<count;++i) {
        if(i)out+=',';
        out+=std::string("{\"n\":\"")+(i%2?"g":"d")+"\",\"v\":{\"a\":0,\"k\":"+
            number(entry.dash_pattern[i%entry.dash_pattern.size()])+"}}";
      }
      out+=",{\"n\":\"o\",\"v\":{\"a\":0,\"k\":"+number(entry.dash_offset)+"}}]";
    }
  } else out+=",\"r\":"+std::to_string(rule==FillRule::even_odd?2:1);
  return out+'}';
}
} // namespace vecto::application::lottie_detail
