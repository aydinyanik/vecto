#include "maze_mesh.hpp"
#include "filled_region_triangulation.hpp"
#include <map>
#include <set>
#include <tuple>

namespace vecto::geometry::maze_detail {
using namespace core;
namespace {
using Key = std::pair<std::int64_t, std::int64_t>;
Key key(Point p, double tolerance) { return {std::llround(p.x/tolerance), std::llround(p.y/tolerance)}; }
double area(const std::vector<Point>& points) {
  double result{};
  for (std::size_t i=1;i+1<points.size();++i) result+=orientation(points[0],points[i],points[i+1]);
  return result*.5;
}
struct Span { double low, high; int cell; bool forward; };
struct Line { Point tangent, normal; double distance; std::vector<Span> spans; };
void register_openings(Mesh& mesh,const std::vector<int>& loop,const std::set<Key>& cutter_vertices) {
  const auto ends=[&](int i) {
    const auto& e=mesh.edges[i];return e.left>=0?std::pair{e.a,e.b}:std::pair{e.b,e.a};
  };
  const auto continues=[&](std::size_t i) {
    const int before=loop[(i+loop.size()-1)%loop.size()],after=loop[i];
    if(std::max(mesh.edges[before].left,mesh.edges[before].right)!=
        std::max(mesh.edges[after].left,mesh.edges[after].right))return false;
    const auto [a,b]=ends(before);const auto [c,d]=ends(after);
    if(!cutter_vertices.contains(key(b,mesh.tolerance)))return false;
    const double dot=(b.x-a.x)*(d.x-c.x)+(b.y-a.y)*(d.y-c.y);
    // Preserve polygon corners; combine the small turns of a flattened arc.
    return dot>=.9659258262890683*std::hypot(b.x-a.x,b.y-a.y)*std::hypot(d.x-c.x,d.y-c.y);
  };
  std::size_t start{};
  while(start<loop.size() && continues(start))++start;
  if(start==loop.size())start=0;
  for(std::size_t used=0;used<loop.size();) {
    std::vector<int> side;double width{};
    do {
      const int edge=loop[(start+used)%loop.size()];side.push_back(edge);
      const auto& e=mesh.edges[edge];width+=std::hypot(e.b.x-e.a.x,e.b.y-e.a.y);++used;
    } while(used<loop.size() && continues((start+used)%loop.size()));
    double accumulated{};int representative=side.back();
    for(const int edge:side) {
      const auto& e=mesh.edges[edge];accumulated+=std::hypot(e.b.x-e.a.x,e.b.y-e.a.y);
      if(accumulated>=width*.5) {representative=edge;break;}
    }
    mesh.opening_widths[representative]=width;
    mesh.opening_edges[representative]=std::move(side);
  }
}
std::vector<std::vector<Point>> simple_cells(const std::vector<Point>& polygon) {
  bool convex=true;
  for(std::size_t i=0;i<polygon.size();++i)
    convex &= orientation(polygon[i],polygon[(i+1)%polygon.size()],polygon[(i+2)%polygon.size()])>=-1e-10;
  if(convex)return {polygon};
  // Frame-clipped concave tiles can contain retraced edges joining disjoint lobes.
  // Resolve each tile separately: unioning tiles would erase the maze's cell graph.
  CanonicalPath path;
  for(std::size_t i=0;i<polygon.size();++i)
    path.elements.push_back({i?PathVerb::line:PathVerb::move,{{polygon[i],{},{}}}});
  path.elements.push_back({PathVerb::close,{}});
  const auto resolved=normalize_canonical_fill(path);
  if(!resolved.path)return {};
  std::vector<std::vector<Point>> result;
  std::vector<Point> contour;
  for(const auto& element:resolved.path->elements) {
    if(element.verb==PathVerb::move)contour.clear();
    if(element.verb==PathVerb::move || element.verb==PathVerb::line) {
      auto point=element.points[0];
      // Retain the source's double-precision shared vertices across adapter rounding.
      for(const auto original:polygon) {
        const double epsilon=std::max({1.,std::abs(original.x),std::abs(original.y)})*2e-7;
        if(std::hypot(point.x-original.x,point.y-original.y)<=epsilon) {point=original;break;}
      }
      contour.push_back(point);
    } else if(element.verb==PathVerb::close && contour.size()>=3)result.push_back(contour);
  }
  return result;
}
}  // namespace
bool input_cells(Mesh& mesh, std::span<const CanonicalPath> inputs, std::string& error) {
  std::set<std::vector<Key>> unique;
  bool bounded{};
  for (const auto& input : inputs) {
    std::vector<Point> polygon;
    bool linear = true;
    for (const auto& element : input.elements) {
      if (element.verb == PathVerb::move) { polygon = {element.points[0]}; linear = true; }
      else if (element.verb == PathVerb::line) polygon.push_back(element.points[0]);
      else if (element.verb == PathVerb::close && linear && polygon.size() >= 3) {
        if (polygon.front() == polygon.back()) polygon.pop_back();
        if (polygon.size() < 3 || std::abs(area(polygon)) < 1e-10) continue;
        if (polygon.size() > 256) { error="Maze input cells exceed the 256-vertex cell budget"; return false; }
        if (area(polygon) < 0) std::ranges::reverse(polygon);
        auto pieces=simple_cells(polygon);
        if(pieces.empty()) {error="Maze could not resolve a clipped input cell";return false;}
        for(auto& piece:pieces) {
          if(area(piece)<0)std::ranges::reverse(piece);
          std::vector<Key> signature;
          for (const auto p:piece) signature.push_back(key(p,mesh.tolerance));
          std::rotate(signature.begin(),std::min_element(signature.begin(),signature.end()),signature.end());
          if (!unique.insert(signature).second) continue; // Multiple paint passes are one room.
          Point center{};
          for (const auto p:piece) {
            center.x+=p.x/piece.size();center.y+=p.y/piece.size();
            if (!bounded) { mesh.bounds={p.x,p.y,0,0}; bounded=true; }
            const double right=std::max(mesh.bounds.x+mesh.bounds.width,p.x), bottom=std::max(mesh.bounds.y+mesh.bounds.height,p.y);
            mesh.bounds.x=std::min(mesh.bounds.x,p.x);mesh.bounds.y=std::min(mesh.bounds.y,p.y);
            mesh.bounds.width=right-mesh.bounds.x;mesh.bounds.height=bottom-mesh.bounds.y;
          }
          mesh.cells.push_back({std::move(piece),center,{}});
          if (mesh.cells.size()>16384) { error="Maze exceeds the 16,384-cell budget"; return false; }
        }
        polygon.clear();
      } else if (element.verb != PathVerb::close) linear=false;
    }
  }
  if (mesh.cells.empty()) { error="Input Cells needs adjoining closed polygon tiles (Delaunay or Pattern Grid Cells)"; return false; }
  return true;
}
bool build_mesh(Mesh& mesh, std::string& error) {
  std::map<std::tuple<std::int64_t,std::int64_t,std::int64_t>,Line> lines;
  for (std::size_t cell=0;cell<mesh.cells.size();++cell) {
    const auto& polygon=mesh.cells[cell].polygon;
    for(std::size_t i=0;i<polygon.size();++i) {
      const auto a=polygon[i],b=polygon[(i+1)%polygon.size()];
      const double length=std::hypot(b.x-a.x,b.y-a.y);
      if(length<=mesh.tolerance)continue;
      Point tangent{(b.x-a.x)/length,(b.y-a.y)/length};
      const bool forward=!(tangent.x < -1e-9 || (std::abs(tangent.x)<1e-9 && tangent.y<0));
      if(!forward) {tangent.x=-tangent.x;tangent.y=-tangent.y;}
      const Point normal{-tangent.y,tangent.x};
      const double distance=normal.x*a.x+normal.y*a.y;
      auto [it,inserted]=lines.try_emplace(std::tuple{std::llround(tangent.x*1e8),std::llround(tangent.y*1e8),
          std::llround(distance/mesh.tolerance)},Line{tangent,normal,distance,{}});
      (void)inserted;
      double low=a.x*tangent.x+a.y*tangent.y,high=b.x*tangent.x+b.y*tangent.y;
      if(low>high)std::swap(low,high);
      it->second.spans.push_back({low,high,static_cast<int>(cell),forward});
    }
  }
  mesh.neighbors.resize(mesh.cells.size());
  // Split collinear spans at every tile vertex, including brick-grid T junctions.
  for(auto& [id,line]:lines) {
    (void)id;
    struct Event {double t;int span;bool begin;};
    std::vector<Event> events;
    for(std::size_t i=0;i<line.spans.size();++i) {
      events.push_back({line.spans[i].low,static_cast<int>(i),true});
      events.push_back({line.spans[i].high,static_cast<int>(i),false});
    }
    std::ranges::sort(events,{},&Event::t);
    std::set<int> active;
    int previous=-1;
    for(std::size_t i=0;i<events.size();) {
      const double start=events[i].t;
      do {if(events[i].begin)active.insert(events[i].span);else active.erase(events[i].span);++i;}
      while(i<events.size() && events[i].t-start<=mesh.tolerance);
      if(i==events.size() || active.empty())continue;
      if(active.size()>2) {error="Maze input cells overlap; use an adjoining, non-overlapping tile layout";return false;}
      const auto point=[&](double t){return Point{line.normal.x*line.distance+line.tangent.x*t,line.normal.y*line.distance+line.tangent.y*t};};
      Edge edge{point(start),point(events[i].t)};
      for(const int index:active) {
        const auto span=line.spans[index];
        auto& side=span.forward?edge.left:edge.right;
        if(side>=0) {error="Maze input cells have overlapping edges";return false;}
        side=span.cell;
      }
      // Collinear vertices do not turn one wall into several tiny openings.
      if(previous>=0) {
        auto& before=mesh.edges[previous];
        if(before.left==edge.left && before.right==edge.right &&
            std::hypot(before.b.x-edge.a.x,before.b.y-edge.a.y)<=mesh.tolerance) {
          before.b=edge.b;continue;
        }
      }
      const int index=static_cast<int>(mesh.edges.size());
      mesh.edges.push_back(edge);
      previous=index;
      if(edge.left>=0)mesh.cells[edge.left].edges.push_back(index);
      if(edge.right>=0)mesh.cells[edge.right].edges.push_back(index);
      if(edge.left>=0 && edge.right>=0) {
        mesh.neighbors[edge.left].push_back(edge.right);mesh.neighbors[edge.right].push_back(edge.left);
      }
    }
  }
  // Automatic openings use positive exterior loops. Retain negative hole loops
  // as chambers for explicitly positioned endpoints.
  std::map<Key,std::vector<int>> outgoing;
  const auto ends=[&](const Edge& e){return e.left>=0?std::pair{e.a,e.b}:std::pair{e.b,e.a};};
  for(std::size_t i=0;i<mesh.edges.size();++i) {
    const auto& e=mesh.edges[i];
    if(e.left<0 || e.right<0)outgoing[key(ends(e).first,mesh.tolerance)].push_back(static_cast<int>(i));
  }
  std::vector<bool> traced(mesh.edges.size());
  mesh.opening_edges.resize(mesh.edges.size());mesh.opening_widths.resize(mesh.edges.size());
  std::set<Key> cutter_vertices;
  for(const auto point:mesh.cutter_vertices)cutter_vertices.insert(key(point,mesh.tolerance));
  for(const auto& [vertex,edges]:outgoing) for(const int first:edges) {
    (void)vertex;
    if(traced[first])continue;
    std::vector<int> loop; std::vector<Point> points;
    int current=first;
    while(!traced[current]) {
      traced[current]=true;loop.push_back(current);
      const auto [a,b]=ends(mesh.edges[current]);points.push_back(a);
      const auto found=outgoing.find(key(b,mesh.tolerance));
      if(found==outgoing.end())break;
      int next=-1; double best=10;
      for(const int candidate:found->second) {
        if(traced[candidate] && candidate!=first)continue;
        const auto [c,d]=ends(mesh.edges[candidate]);
        const double angle=std::atan2((b.x-a.x)*(d.y-c.y)-(b.y-a.y)*(d.x-c.x),(b.x-a.x)*(d.x-c.x)+(b.y-a.y)*(d.y-c.y));
        if(angle<best) {best=angle;next=candidate;}
      }
      if(next<0)break;
      current=next;
    }
    const double signed_area=area(points);
    if(current==first && std::abs(signed_area)>mesh.tolerance*mesh.tolerance) {
      const bool outside=signed_area>0;
      for(const int e:loop)mesh.edges[e].outside=outside;
      register_openings(mesh,loop,cutter_vertices);
      std::vector<int> openings;
      for(const int e:loop)if(!mesh.opening_edges[e].empty())openings.push_back(e);
      mesh.contours.push_back({std::move(points),std::move(openings),outside});
    }
  }
  std::vector<bool> visited(mesh.cells.size());
  for(std::size_t start=0;start<mesh.cells.size();++start) {
    auto& neighbors=mesh.neighbors[start];
    std::ranges::sort(neighbors);neighbors.erase(std::unique(neighbors.begin(),neighbors.end()),neighbors.end());
    if(visited[start])continue;
    std::vector<int> cells{static_cast<int>(start)},boundary;visited[start]=true;
    for(std::size_t i=0;i<cells.size();++i) {
      for(const int next:mesh.neighbors[cells[i]])if(!visited[next]) {visited[next]=true;cells.push_back(next);}
      for(const int e:mesh.cells[cells[i]].edges)
        if(mesh.edges[e].outside && !mesh.opening_edges[e].empty())boundary.push_back(e);
    }
    mesh.components.push_back(std::move(cells));mesh.boundaries.push_back(std::move(boundary));
  }
  return true;
}
namespace {
bool append_region_route(CanonicalPath& output,const std::vector<RegionRing>& rings,Point entrance,Point exit) {
  const auto append=[&](Point p){output.elements.push_back({PathVerb::line,{{p,{},{}}}});};
  std::vector<RegionRing> triangles;
  if(!triangulate_filled_rings(rings,FillRule::non_zero,triangles,{}))return false;
  const auto contains=[](const RegionRing& t,Point p){
    const auto a=orientation(t[0],t[1],p),b=orientation(t[1],t[2],p),c=orientation(t[2],t[0],p);
    return (a>=-1e-6 && b>=-1e-6 && c>=-1e-6)||(a<=1e-6 && b<=1e-6 && c<=1e-6);
  };
  int first=-1,last=-1;
  for(std::size_t i=0;i<triangles.size();++i) {
    if(contains(triangles[i],entrance))first=static_cast<int>(i);
    if(contains(triangles[i],exit))last=static_cast<int>(i);
  }
  if(first<0||last<0)return false;
  std::vector<int> parent(triangles.size(),-1),queue{first};std::vector<Point> portal(triangles.size());parent[first]=first;
  for(std::size_t i=0;i<queue.size() && parent[last]<0;++i)for(std::size_t n=0;n<triangles.size();++n) {
    if(parent[n]>=0)continue;
    std::vector<Point> shared;
    for(auto a:triangles[queue[i]])for(auto b:triangles[n])if(std::hypot(a.x-b.x,a.y-b.y)<1e-6)shared.push_back(a);
    if(shared.size()==2) {parent[n]=queue[i];portal[n]=midpoint(shared[0],shared[1]);queue.push_back(static_cast<int>(n));}
  }
  if(parent[last]<0)return false;
  std::vector<Point> points;
  for(int t=last;t!=first;t=parent[t])points.push_back(portal[t]);
  for(auto i=points.rbegin();i!=points.rend();++i)append(*i);
  append(exit);return true;
}
bool convex_polygon(const std::vector<Point>& polygon) {
  for(std::size_t i=0;i<polygon.size();++i)
    if(orientation(polygon[i],polygon[(i+1)%polygon.size()],polygon[(i+2)%polygon.size()]) < -1e-8)return false;
  return true;
}
}
bool contains_point(const std::vector<Point>& polygon,Point p) {
  bool inside{};
  for(std::size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++) {
    const auto a=polygon[i],b=polygon[j];
    if((a.y>p.y)!=(b.y>p.y) && p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x)inside=!inside;
  }
  return inside;
}
bool append_cell_route(CanonicalPath& output,const Cell& cell,Point entrance,Point exit) {
  if(convex_polygon(cell.polygon)) {
    for(const auto p:{cell.center,exit})output.elements.push_back({PathVerb::line,{{p,{},{}}}});
    return true;
  }
  // Reuse interior triangulation for concave tiles and endpoint chambers.
  return append_region_route(output,{cell.polygon},entrance,exit);
}
bool append_hole_route(CanonicalPath& output,const Mesh& mesh,int contour,Point entrance,Point exit) {
  const auto& hole=mesh.contours[contour];
  std::vector<RegionRing> rings{{hole.polygon.rbegin(),hole.polygon.rend()}};
  for(const auto& boundary:mesh.contours)
    if(boundary.outside && contains_point(hole.polygon,boundary.polygon.front()))
      rings.emplace_back(boundary.polygon.rbegin(),boundary.polygon.rend());
  if(rings.size()==1 && convex_polygon(rings.front())) {
    output.elements.push_back({PathVerb::line,{{exit,{},{}}}});return true;
  }
  return append_region_route(output,rings,entrance,exit);
}
}  // namespace vecto::geometry::maze_detail
