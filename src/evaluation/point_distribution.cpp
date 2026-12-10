#include "point_distribution.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"
#include <cmath>
#include <algorithm>
#include <map>
namespace vecto::core {
namespace {
double distance_to_line(Point p, Point a, Point b) {
  const auto length = std::hypot(b.x-a.x,b.y-a.y);
  return length < 1e-12 ? std::hypot(p.x-a.x,p.y-a.y) :
      std::abs((b.x-a.x)*(a.y-p.y)-(a.x-p.x)*(b.y-a.y))/length;
}
void flatten(const std::array<Point,4>& c, std::vector<Point>& out, double tolerance, int depth=0) {
  if (out.size() >= 100000) return;
  if (depth >= 16 || (distance_to_line(c[1],c[0],c[3]) <= tolerance &&
                     distance_to_line(c[2],c[0],c[3]) <= tolerance)) {out.push_back(c[3]);return;}
  const auto mid=[](Point a,Point b){return Point{(a.x+b.x)/2,(a.y+b.y)/2};};
  const auto a=mid(c[0],c[1]), b=mid(c[1],c[2]), d=mid(c[2],c[3]);
  const auto e=mid(a,b), f=mid(b,d), g=mid(e,f);
  flatten({c[0],a,e,g},out,tolerance,depth+1); flatten({g,f,d,c[3]},out,tolerance,depth+1);
}
}
std::vector<ReferencePolyline> flatten_point_reference(std::span<const DrawItem> items,AffineTransform inv,EvaluationQuality quality) {
  std::vector<ReferencePolyline> lines;
  const double tolerance=quality==EvaluationQuality::final?.05:quality==EvaluationQuality::interactive?1.:.25;
  std::size_t group=0,total=0;
  for(const auto& item:items) {
    if(!item.path)continue;
    const auto matrix=compose(inv,item.world_matrix);
    ReferencePolyline line;line.rule=item.path->fill_rule;line.group=group++;
    Point cursor{},first{};
    const auto finish=[&] {
      total+=line.points.size();
      if(!line.points.empty())lines.push_back(std::move(line));
      line={};line.rule=item.path->fill_rule;line.group=group-1;
    };
    for(const auto& e:item.path->elements) {
      const auto p=[&](int i){return transform_point(matrix,e.points[i]);};
      if(e.verb==PathVerb::move) {finish();cursor=first=p(0);line.points.push_back(cursor);}
      else if(e.verb==PathVerb::line) {cursor=p(0);line.points.push_back(cursor);}
      else if(e.verb==PathVerb::quadratic) {
        const auto c=p(0),end=p(1);
        flatten({cursor,{cursor.x+(c.x-cursor.x)*2/3,cursor.y+(c.y-cursor.y)*2/3},
          {end.x+(c.x-end.x)*2/3,end.y+(c.y-end.y)*2/3},end},line.points,tolerance);cursor=end;
      } else if(e.verb==PathVerb::cubic) {const auto end=p(2);flatten({cursor,p(0),p(1),end},line.points,tolerance);cursor=end;}
      else if(e.verb==PathVerb::close) {line.closed=true;if(line.points.size()>1)line.points.push_back(first);finish();cursor=first;}
      if(e.verb!=PathVerb::close)line.anchors.push_back(cursor);
      if(total+line.points.size()>100000)return {};
    }
    finish();
  }
  return lines;
}
bool point_reference_contains(std::span<const ReferencePolyline> lines,Point p) {
  std::size_t group=0;int winding=0;FillRule rule=FillRule::non_zero;bool begun=false;
  const auto inside=[&]{return rule==FillRule::even_odd?winding%2!=0:winding!=0;};
  for(const auto& line:lines) {
    if(!line.closed||line.points.size()<3)continue;
    if(begun&&line.group!=group){if(inside())return true;winding=0;}
    group=line.group;rule=line.rule;begun=true;
    for(std::size_t i=1;i<line.points.size();++i) {
      const auto a=line.points[i-1],b=line.points[i];
      const double side=(b.x-a.x)*(p.y-a.y)-(p.x-a.x)*(b.y-a.y);
      if(a.y<=p.y&&b.y>p.y&&side>0)++winding;
      if(a.y>p.y&&b.y<=p.y&&side<0)--winding;
    }
  }
  return inside();
}
// Integrate scanline union widths. Work is bounded independently of the requested
// population; density on intersecting/curved reference fills is an approximation.
double point_reference_area(std::span<const ReferencePolyline> lines) {
  double low=1e300,high=-1e300;std::size_t edges=0;
  for(const auto& line:lines)if(line.closed)for(const auto p:line.points) {
    low=std::min(low,p.y);high=std::max(high,p.y);++edges;
  }
  if(high<=low||!edges)return 0;
  const auto rows=std::clamp<std::size_t>(2000000/edges,16,1024);
  const double dy=(high-low)/rows;double area=0;
  struct Crossing {double x;int winding;};
  for(std::size_t row=0;row<rows;++row) {
    const double y=low+(row+.5)*dy;
    std::map<std::size_t,std::vector<Crossing>> groups;
    std::map<std::size_t,FillRule> rules;
    for(const auto& line:lines)if(line.closed) {
      rules[line.group]=line.rule;
      for(std::size_t i=1;i<line.points.size();++i) {
        const auto a=line.points[i-1],b=line.points[i];
        if((a.y<=y&&b.y>y)||(b.y<=y&&a.y>y))
          groups[line.group].push_back({a.x+(b.x-a.x)*(y-a.y)/(b.y-a.y),b.y>a.y?1:-1});
      }
    }
    std::vector<std::pair<double,double>> intervals;
    for(auto& [group,crossings]:groups) {
      std::ranges::sort(crossings,{},&Crossing::x);int winding=0;double start=0;
      const auto inside=[&]{return rules[group]==FillRule::even_odd?winding%2!=0:winding!=0;};
      for(const auto crossing:crossings) {
        const bool before=inside();winding+=crossing.winding;
        if(!before&&inside())start=crossing.x;
        if(before&&!inside())intervals.emplace_back(start,crossing.x);
      }
    }
    std::ranges::sort(intervals);double end=-1e300;
    for(const auto& [a,b]:intervals){area+=std::max(0.,b-std::max(a,end))*dy;end=std::max(end,b);}
  }
  return area;
}

}
