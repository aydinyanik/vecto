#include "maze_mesh.hpp"
#include <set>

namespace vecto::geometry::maze_detail {
namespace {
bool inside(Point p,const std::vector<Point>& polygon) {
  bool result{};
  for(std::size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++) {
    const auto a=polygon[i],b=polygon[j];
    if((a.y>p.y)!=(b.y>p.y) && p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x)result=!result;
  }
  return result;
}
bool visible(Point a,Point b,const Mesh& mesh,const std::set<int>& cells,const std::vector<bool>& removed) {
  std::vector<double> cuts{0,1};
  const double length=std::hypot(b.x-a.x,b.y-a.y);
  if(length<mesh.tolerance)return true;
  for(const auto cell:cells)for(const auto index:mesh.cells[cell].edges) {
    const auto& e=mesh.edges[index];
    const double denominator=(b.x-a.x)*(e.b.y-e.a.y)-(b.y-a.y)*(e.b.x-e.a.x);
    if(std::abs(denominator)<1e-10) {
      if(!removed[index] && std::abs(orientation(a,b,e.a))<=mesh.tolerance*length) {
        const auto projection=[&](Point p){return ((p.x-a.x)*(b.x-a.x)+(p.y-a.y)*(b.y-a.y))/(length*length);};
        const auto first=projection(e.a),last=projection(e.b);
        if(std::min(first,last)<1-1e-8 && std::max(first,last)>1e-8)return false;
      }
      continue;
    }
    const double t=((e.a.x-a.x)*(e.b.y-e.a.y)-(e.a.y-a.y)*(e.b.x-e.a.x))/denominator;
    const double u=((e.a.x-a.x)*(b.y-a.y)-(e.a.y-a.y)*(b.x-a.x))/denominator;
    if(t<=1e-8 || t>=1-1e-8 || u< -1e-8 || u>1+1e-8)continue;
    // Even grazing a retained wall's corner is not a safe shortcut.
    if(!removed[index])return false;
    cuts.push_back(t);
  }
  std::ranges::sort(cuts);
  for(std::size_t i=1;i<cuts.size();++i) {
    if(cuts[i]-cuts[i-1]<1e-8)continue;
    const auto t=(cuts[i]+cuts[i-1])*.5;const Point p{a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t};
    if(std::ranges::none_of(cells,[&](int cell){return inside(p,mesh.cells[cell].polygon);}))return false;
  }
  return true;
}
}
void smooth_route(core::CanonicalPath& path,const Mesh& mesh,const std::vector<int>& owners,
    const std::vector<bool>& removed,double amount) {
  if(amount<=0 || path.elements.size()<3)return;
  const auto original=path.elements;path.elements.resize(1);
  const auto lookahead=static_cast<std::size_t>(2+std::floor(amount*14));
  for(std::size_t start=0;start+1<original.size();) {
    const auto end=std::min(start+lookahead,original.size()-1);std::size_t best=start+1;
    for(auto candidate=end;candidate>start+1;--candidate) {
      std::set<int> cells;
      for(auto i=start;i<=candidate;++i)cells.insert(owners[i]);
      if(visible(original[start].points[0],original[candidate].points[0],mesh,cells,removed)) {best=candidate;break;}
    }
    path.elements.push_back(original[best]);start=best;
  }
}
}  // namespace vecto::geometry::maze_detail
