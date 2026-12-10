#include "maze_mesh.hpp"
#include "filled_region_triangulation.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::geometry::maze_detail {
namespace {
using namespace core;
CanonicalPath polygon_path(const std::vector<Point>& points) {
  CanonicalPath path;
  for(std::size_t i=0;i<points.size();++i) {
    const auto p=points[i];path.elements.push_back({i?PathVerb::line:PathVerb::move,{{p,{},{}}}});
    if(!i)path.bounds={p.x,p.y,0,0};
    const double right=std::max(p.x,path.bounds.x+path.bounds.width),bottom=std::max(p.y,path.bounds.y+path.bounds.height);
    path.bounds.x=std::min(path.bounds.x,p.x);path.bounds.y=std::min(path.bounds.y,p.y);
    path.bounds.width=right-path.bounds.x;path.bounds.height=bottom-path.bounds.y;
  }
  path.elements.push_back({PathVerb::close,{}});return path;
}
bool overlaps(Rect a,Rect b) {
  return a.x<=b.x+b.width && b.x<=a.x+a.width && a.y<=b.y+b.height && b.y<=a.y+a.height;
}
bool inside(Point p,const RegionRing& ring) {
  bool value{};
  for(std::size_t i=0,j=ring.size()-1;i<ring.size();j=i++) {
    const auto a=ring[i],b=ring[j];
    if((a.y>p.y)!=(b.y>p.y) && p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x)value=!value;
  }
  return value;
}
void restore_vertices(RegionRing& ring,const RegionRing& original,const std::vector<RegionRing>& mask) {
  // PathOps uses float coordinates. Recover shared double-precision intersections
  // so independently clipped adjoining cells retain exactly the same portals.
  std::vector<Point> candidates=original;
  for(const auto& contour:mask)for(std::size_t j=0;j<contour.size();++j) {
    const auto c=contour[j],d=contour[(j+1)%contour.size()];candidates.push_back(c);
    for(std::size_t i=0;i<original.size();++i) {
      const auto a=original[i],b=original[(i+1)%original.size()];
      const double den=(b.x-a.x)*(d.y-c.y)-(b.y-a.y)*(d.x-c.x);
      if(std::abs(den)<1e-12)continue;
      const double t=((c.x-a.x)*(d.y-c.y)-(c.y-a.y)*(d.x-c.x))/den;
      const double u=((c.x-a.x)*(b.y-a.y)-(c.y-a.y)*(b.x-a.x))/den;
      if(t>=-1e-8 && t<=1+1e-8 && u>=-1e-8 && u<=1+1e-8)candidates.push_back({a.x+t*(b.x-a.x),a.y+t*(b.y-a.y)});
    }
  }
  for(auto& p:ring) {
    double best=std::max({1.,std::abs(p.x),std::abs(p.y)})*5e-7;Point replacement=p;
    for(const auto q:candidates)if(const double distance=std::hypot(q.x-p.x,q.y-p.y);distance<best) {best=distance;replacement=q;}
    p=replacement;
  }
}
}
bool cut_cells(Mesh& mesh,std::span<const core::CanonicalPath> cutters,core::MazeCutMode mode,std::string& error) try {
  if(cutters.empty())return true;
  std::vector<std::shared_ptr<const CanonicalPath>> operands;
  std::size_t segments{};
  for(const auto& cutter:cutters) {
    auto flat=flatten_soft_body_path(cutter,.1);flat.bounds=cutter.bounds;segments+=flat.elements.size();
    if(segments>8192) {error="Maze cutters exceed the 8,192-segment budget";return false;}
    if(!flat.elements.empty())operands.push_back(std::make_shared<const CanonicalPath>(std::move(flat)));
  }
  const auto merged=evaluate_boolean_paths(operands,BooleanMode::union_);
  if(!merged.path) {error="Maze cutters need closed vector shapes";return false;}
  const auto mask=flatten_collision_boundaries(*merged.path,.1);
  std::vector<CanonicalPath> pieces;std::size_t work{};
  for(const auto& cell:mesh.cells) {
    auto tile=polygon_path(cell.polygon);
    if(!overlaps(tile.bounds,merged.path->bounds)) {
      if(mode==MazeCutMode::subtract)pieces.push_back(std::move(tile));
      continue;
    }
    work+=cell.polygon.size()*segments;
    if(work>16'000'000) {error="Maze cutter intersection budget exceeded; simplify cutters or increase Cell Size";return false;}
    const auto clipped=evaluate_boolean_paths({std::make_shared<const CanonicalPath>(tile),merged.path},
        mode==MazeCutMode::subtract?BooleanMode::difference:BooleanMode::intersection);
    if(!clipped.path) {error="Maze could not clip input cells";return false;}
    auto rings=flatten_collision_boundaries(*clipped.path,.1);
    for(auto& ring:rings)restore_vertices(ring,cell.polygon,mask);
    bool nested{};
    for(std::size_t i=0;i<rings.size();++i)for(std::size_t j=0;j<rings.size();++j)
      if(i!=j && !rings[i].empty() && inside(rings[i].front(),rings[j]))nested=true;
    if(nested) {
      std::vector<RegionRing> triangles;
      if(!triangulate_filled_rings(rings,clipped.path->fill_rule,triangles,{})) {error="Maze could not preserve a cutter hole";return false;}
      rings=std::move(triangles);
    }
    for(const auto& ring:rings)if(ring.size()>=3)pieces.push_back(polygon_path(ring));
  }
  mesh.cells.clear();mesh.bounds={};
  for(const auto& ring:mask)mesh.cutter_vertices.insert(mesh.cutter_vertices.end(),ring.begin(),ring.end());
  if(pieces.empty())return true;
  return input_cells(mesh,pieces,error);
} catch(const std::exception& exception) {
  error=std::string("Maze cutter geometry: ")+exception.what();return false;
}
}  // namespace vecto::geometry::maze_detail
