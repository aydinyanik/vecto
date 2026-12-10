#include "maze_mesh.hpp"
#include <map>
#include <set>

namespace vecto::geometry::maze_detail {
namespace {
using Key=std::pair<std::int64_t,std::int64_t>;
Key key(Point p,double tolerance) {return {std::llround(p.x/tolerance),std::llround(p.y/tolerance)};}
bool boundary(const Edge& edge) {return edge.left<0 || edge.right<0;}
}
void clean_border_walls(const Mesh& mesh,std::vector<bool>& removed,double stub_length) {
  if(stub_length<=0)return;
  std::map<Key,std::vector<int>> attached;std::set<Key> border_vertices;
  for(std::size_t i=0;i<mesh.edges.size();++i) {
    if(removed[i])continue;
    const auto& edge=mesh.edges[i];const auto a=key(edge.a,mesh.tolerance),b=key(edge.b,mesh.tolerance);
    attached[a].push_back(static_cast<int>(i));attached[b].push_back(static_cast<int>(i));
    if(boundary(edge)) {border_vertices.insert(a);border_vertices.insert(b);}
  }
  for(const auto& [start,edges]:attached) {
    if(edges.size()!=1 || border_vertices.contains(start))continue;
    std::vector<int> chain;auto cursor=start;int index=edges.front();double total{};
    while(index>=0 && !removed[index] && !boundary(mesh.edges[index])) {
      const auto& edge=mesh.edges[index];total+=std::hypot(edge.a.x-edge.b.x,edge.a.y-edge.b.y);chain.push_back(index);
      if(total>stub_length)break;
      cursor=key(edge.a,mesh.tolerance)==cursor?key(edge.b,mesh.tolerance):key(edge.a,mesh.tolerance);
      if(border_vertices.contains(cursor)) {for(const auto item:chain)removed[item]=true;break;}
      const auto& next=attached[cursor];
      if(next.size()!=2)break;
      index=next[0]==index?next[1]:next[0];
    }
  }
}
}  // namespace vecto::geometry::maze_detail
