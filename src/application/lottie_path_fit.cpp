#include "lottie_path_fit.hpp"
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
std::string point(Point p) {return '['+number(p.x)+','+number(p.y)+']';}
std::string value(const std::vector<ShapeCubic>& cubics,std::size_t first,std::size_t count,bool closed) {
  std::string vertices="[",in="[",out="[";
  const auto append=[&](Point p,Point a,Point b) {
    if(vertices.size()>1) {vertices+=',';in+=',';out+=',';}
    vertices+=point(p);in+=point({a.x-p.x,a.y-p.y});out+=point({b.x-p.x,b.y-p.y});
  };
  for(std::size_t i=0;i<count;++i) {
    const auto& c=cubics[first+i];
    const auto incoming=i?cubics[first+i-1][2]:closed?cubics[first+count-1][2]:c[0];
    append(c[0],incoming,c[1]);
  }
  if(!closed) {const auto& c=cubics[first+count-1];append(c[3],c[2],c[3]);}
  return "{\"v\":"+vertices+"],\"i\":"+in+"],\"o\":"+out+"],\"c\":"+(closed?"true":"false")+'}';
}
constexpr std::string_view hold_suffix=",\"h\":1";
constexpr std::string_view linear_suffix=",\"o\":{\"x\":0.333333333333333,\"y\":0.333333333333333},\"i\":{\"x\":0.666666666666667,\"y\":0.666666666666667}";
std::string key_prefix(double time) {return "{\"t\":"+number(time)+",\"s\":[";}
std::string_view key_suffix(bool hold,bool last) {return last?std::string_view{}:hold?hold_suffix:linear_suffix;}
std::string key(const ShapeKey& k,double time,std::size_t first,std::size_t count,bool closed,bool last) {
  return key_prefix(time)+value(k.cubics,first,count,closed)+']'+std::string(key_suffix(k.hold,last))+'}';
}
}
std::vector<std::size_t> shape_value_sizes(const PathFit& fit,const std::vector<ShapeCubic>& cubics) {
  std::vector<std::size_t> result;std::size_t first{};
  for(const auto& contour:fit.contours) {
    result.push_back(value(cubics,first,contour.spans.size(),contour.closed).size());first+=contour.spans.size();
  }
  return result;
}
ShapeData shape_animation(Planner& plan,const PathFit& fit,const std::vector<ShapeKey>& keys,
    const std::vector<BaselineKey>& baseline) {
  ShapeData result;std::size_t first{};double left=INFINITY,top=INFINITY,right=-INFINITY,bottom=-INFINITY;
  for(const auto& contour:fit.contours) {
    check(plan.stop);const auto count=contour.spans.size(),vertices=count+(contour.closed?0:1);
    const std::string prefix="{\"ty\":\"sh\",\"ks\":{\"a\":1,\"k\":[",suffix="]}}";
    if(!result.json.empty()) {result.json+=',';++result.unreduced_bytes;}
    result.json+=prefix;result.unreduced_bytes+=prefix.size()+suffix.size();
    for(std::size_t i=0;i<keys.size();++i) {
      check(plan.stop);if(i)result.json+=',';
      result.json+=key(keys[i],plan.result.output_frame(keys[i].frame),first,count,contour.closed,i+1==keys.size());
      if(result.json.size()>max_json_bytes)throw std::runtime_error("Animated paths exceed the 64 MiB JSON budget; shorten the range or reduce detail.");
    }
    result.json+=suffix;
    for(std::size_t i=0;i<baseline.size();++i) {
      check(plan.stop);
      const auto& k=baseline[i];
      result.unreduced_bytes+=key_prefix(plan.result.output_frame(k.frame)).size()+k.sizes[&contour-fit.contours.data()]+2+
          key_suffix(k.hold,i+1==baseline.size()).size()+(i?1:0);
    }
    ++result.paths;result.keys+=keys.size();result.vertices+=vertices;
    result.vertex_keys+=vertices*keys.size();result.unreduced_keys+=baseline.size();first+=count;
  }
  for(const auto& k:keys)for(const auto& c:k.cubics)for(const auto p:c) {
    left=std::min(left,p.x);top=std::min(top,p.y);right=std::max(right,p.x);bottom=std::max(bottom,p.y);
  }
  result.bounds={left,top,right-left,bottom-top};return result;
}
} // namespace vecto::application::lottie_detail
