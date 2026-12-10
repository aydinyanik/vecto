#include "pixel_selection_contours.hpp"
#include <stdexcept>
#include <unordered_map>

namespace vecto::core {
std::shared_ptr<const PixelSelectionContours> build_pixel_selection_contours(
    PixelRect r, std::span<const std::uint8_t> coverage, std::stop_token stop) {
  struct Vertex { int x{}, y{}; bool operator==(const Vertex&) const = default; };
  struct Edge { Vertex from, to; int direction{}; bool used{}; };
  std::vector<Edge> edges;
  const auto add = [&](int x, int y, int xx, int yy, int direction) {
    if (edges.size() >= 1000000) throw std::runtime_error("Selection boundary is too complex; increase tolerance or simplify the selection");
    edges.push_back({{x+r.x,y+r.y},{xx+r.x,yy+r.y},direction,false});
  };
  // Scan rows once in memory order. Edges are oriented with selected pixels to
  // their right, so rings and holes connect without restarting the dash phase.
  for (int y=0;y<=r.height;++y) {
    check_pixel_selection_work(r,stop);
    int start=0, previous=0;
    bool left=false;
    for (int x=0;x<=r.width;++x) {
      const bool below = y<r.height && x<r.width && coverage[std::size_t(y)*r.width+x]>=128;
      const bool above = y>0 && x<r.width && coverage[std::size_t(y-1)*r.width+x]>=128;
      const int edge = int(below)-int(above);
      if (edge!=previous) {
        if (previous==1) add(start,y,x,y,0);
        else if (previous==-1) add(x,y,start,y,2);
        start=x; previous=edge;
      }
      if (left!=below) {
        if (below) add(x,y+1,x,y,3);
        else add(x,y,x,y+1,1);
      }
      left=below;
    }
  }
  const auto key = [](Vertex v) { return (std::uint64_t(std::uint32_t(v.x))<<32)|std::uint32_t(v.y); };
  struct Outgoing { std::array<std::uint32_t,2> edges{}; unsigned count{}; };
  std::unordered_map<std::uint64_t,Outgoing> outgoing;
  outgoing.reserve(edges.size());
  for (std::size_t i=0;i<edges.size();++i) {
    if ((i&4095)==0) check_pixel_selection_work(r,stop);
    auto& next=outgoing[key(edges[i].from)];
    if (next.count==2) throw std::runtime_error("Invalid selection contour junction");
    next.edges[next.count++]=static_cast<std::uint32_t>(i);
  }
  auto result=std::make_shared<PixelSelectionContours>();
  result->bounds=r;
  std::size_t traced=0;
  for (std::size_t first=0;first<edges.size();++first) {
    if (edges[first].used) continue;
    std::vector<Point> path;
    const auto origin=edges[first].from;
    path.push_back({double(origin.x),double(origin.y)});
    auto current=first;
    int previous_direction=-1;
    for (;;) {
      if ((traced++&4095)==0) check_pixel_selection_work(r,stop);
      auto& edge=edges[current];
      edge.used=true;
      const Point end{double(edge.to.x),double(edge.to.y)};
      if (previous_direction==edge.direction) path.back()=end;
      else path.push_back(end);
      previous_direction=edge.direction;
      if (edge.to==origin) break;
      const auto found=outgoing.find(key(edge.to));
      if (found==outgoing.end()) throw std::runtime_error("Open selection contour");
      int best=5;
      std::size_t next=current;
      for (unsigned n=0;n<found->second.count;++n) {
        const auto candidate=found->second.edges[n];
        if (edges[candidate].used) continue;
        const int turn=(edges[candidate].direction-edge.direction+4)%4;
        const int priority=turn==1 ? 0 : turn==0 ? 1 : turn==3 ? 2 : 3;
        if (priority<best) { best=priority; next=candidate; }
      }
      if (best==5) throw std::runtime_error("Open selection contour");
      current=next;
    }
    // The first scanned edge may start in the middle of a straight run. Merge
    // that run across the closing seam as well as inside the ring.
    if (path.size()>4) {
      const auto before=path[path.size()-2], first_point=path.front(), after=path[1];
      if ((before.x==first_point.x && first_point.x==after.x) || (before.y==first_point.y && first_point.y==after.y)) {
        path.erase(path.begin()); path.back()=path.front();
      }
    }
    result->point_count+=path.size();
    result->paths.push_back(std::move(path));
  }
  return result;
}
} // namespace vecto::core
