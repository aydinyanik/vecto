#include "pattern_grid_geometry.hpp"
#include "primitive_point_geometry.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <map>
#include <tuple>

namespace vecto::core::pattern_grid_detail {
namespace {
void clip_half_plane(const Polygon& polygon, Point normal, double distance, Polygon& out) {
  out.clear();
  if (polygon.empty()) return;
  out.reserve(polygon.size()+1);
  auto previous = polygon.back();
  double before = previous.x*normal.x + previous.y*normal.y - distance;
  for (const auto point : polygon) {
    const double after = point.x*normal.x + point.y*normal.y - distance;
    if ((after <= 0) != (before <= 0)) out.push_back(lerp(previous,point,before/(before-after)));
    if (after <= 0) out.push_back(point);
    previous=point; before=after;
  }
}
double noise(std::int64_t x, std::int64_t y, std::uint32_t seed) {
  auto h = static_cast<std::uint64_t>(x)*0x9e3779b97f4a7c15ull ^
      static_cast<std::uint64_t>(y)*0xbf58476d1ce4e5b9ull ^ seed;
  h=(h^(h>>30))*0xbf58476d1ce4e5b9ull; h=(h^(h>>27))*0x94d049bb133111ebull;
  return static_cast<double>((h^(h>>31))>>11)/9007199254740992.0-0.5;
}
double smooth_noise(Point p, std::uint32_t seed) {
  const auto x = static_cast<std::int64_t>(std::floor(p.x));
  const auto y = static_cast<std::int64_t>(std::floor(p.y));
  const double u = p.x - x, v = p.y - y;
  const double sx = u*u*(3-2*u), sy = v*v*(3-2*v);
  return std::lerp(std::lerp(noise(x,y,seed),noise(x+1,y,seed),sx),
      std::lerp(noise(x,y+1,seed),noise(x+1,y+1,seed),sx),sy);
}
struct EdgeGroup { Point tangent, normal; double distance; std::vector<std::pair<double,double>> spans; };
using EdgeKey = std::tuple<std::int64_t,std::int64_t,std::int64_t>;
void edge(std::map<EdgeKey,EdgeGroup>& edges, Point a, Point b) {
  Point d=sub(b,a); const double length=std::hypot(d.x,d.y);
  if (length < 1e-8) return;
  d=mul(d,1/length);
  if (d.x < -1e-9 || (std::abs(d.x)<1e-9 && d.y<0)) d=mul(d,-1);
  const Point normal{-d.y,d.x};
  const double distance=normal.x*a.x+normal.y*a.y;
  const EdgeKey key{std::llround(d.x*1e8),std::llround(d.y*1e8),std::llround(distance*1e6)};
  auto [it,inserted]=edges.try_emplace(key,EdgeGroup{d,normal,distance,{}});
  (void)inserted;
  double low=a.x*d.x+a.y*d.y, high=b.x*d.x+b.y*d.y;
  if(low>high)std::swap(low,high);
  it->second.spans.emplace_back(low,high);
}
}
Polygon half_plane(const Polygon& polygon, Point normal, double distance) {
  Polygon out;
  clip_half_plane(polygon,normal,distance,out);
  return out;
}
} // namespace vecto::core::pattern_grid_detail

namespace vecto::core {
CanonicalPath make_pattern_grid_path(const PrimitiveIntent& primitive, std::vector<PatternGridCell>* members,
                                    const PrimitivePointFields* points) {
  using namespace pattern_grid_detail;
  CanonicalPath path;
  if (members) members->clear();
  const auto& g=primitive.pattern_grid;
  const double gap_y = g.constrain_gaps ? g.gap_x : g.gap_y;
  if (!valid_pattern_grid(g) || primitive.width<1e-8 || primitive.height<1e-8) return path;
  const double radians=g.rotation*pi/180;
  const double cosine=std::cos(radians), sine=std::sin(radians);
  const auto transform=[&](Point p) {
    p={p.x*g.size,p.y*g.size*g.aspect}; p.x+=g.shear*p.y;
    return add({p.x*cosine-p.y*sine,p.x*sine+p.y*cosine},{g.offset_x,g.offset_y});
  };
  const auto inverse=[&](Point p) {
    p=rotate(sub(p,{g.offset_x,g.offset_y}),-radians); p.x-=g.shear*p.y;
    return Point{p.x/g.size,p.y/(g.size*g.aspect)};
  };
  const double w=primitive.width/2, h=primitive.height/2;
  double left=1e100,top=1e100,right=-1e100,bottom=-1e100;
  for(auto p:rectangle(-w,-h,2*w,2*h)) {
    p=inverse(p); left=std::min(left,p.x);right=std::max(right,p.x);
    top=std::min(top,p.y);bottom=std::max(bottom,p.y);
  }
  Mesh mesh;
  switch(g.mode) {
    case PatternGridMode::polar: radial(mesh,g,primitive.width/g.size,primitive.height/g.size); break;
    case PatternGridMode::voronoi: voronoi(mesh,g,primitive.width/g.size,primitive.height/g.size); break;
    case PatternGridMode::hat: hat(mesh,g,{left-g.jitter,top-g.jitter,
        right-left+2*g.jitter,bottom-top+2*g.jitter}); break;
    case PatternGridMode::penrose: penrose(mesh,g); break;
    default: periodic(mesh,g,{left,top,right-left,bottom-top}); break;
  }
  std::map<EdgeKey,EdgeGroup> edges;
  bool first=true;
  const auto append=[&](PathVerb verb,Point p) {
    path.elements.push_back({verb,{{p,{},{}}}});
    if(first) { path.bounds={p.x,p.y,0,0};first=false; }
    const double r=std::max(path.bounds.x+path.bounds.width,p.x);
    const double b=std::max(path.bounds.y+path.bounds.height,p.y);
    path.bounds.x=std::min(path.bounds.x,p.x);path.bounds.y=std::min(path.bounds.y,p.y);
    path.bounds.width=r-path.bounds.x;path.bounds.height=b-path.bounds.y;
  };
  const auto perturb_with=[&](const PatternGridIntent& v,Point p) {
    if(v.jitter==0)return p;
    return add(p,{v.jitter*smooth_noise(p,g.seed)*2,v.jitter*smooth_noise(p,g.seed^0x753ab1u)*2});
  };
  const auto perturb=[&](Point p) { return perturb_with(g,p); };
  // Per point a lattice vertex transforms and varies with the values read at its
  // un-driven position (without gaps); a cell's gaps are read at its un-driven center.
  auto values=points?std::optional{point_scratch(primitive)}:std::nullopt;
  const auto read=[&](Point rest)->const PatternGridIntent& { points->apply(*values,rest); return values->pattern_grid; };
  const auto gaps_at=[&](std::optional<Point> c)->std::pair<double,double> {
    if(!c)return {};
    if(!values)return {g.gap_x,gap_y};
    const auto& v=read(transform(*c));
    return {v.gap_x,v.constrain_gaps?v.gap_x:v.gap_y};
  };
  const auto place=[&](Point p,std::optional<Point> c,std::pair<double,double> gaps) {
    const auto inset=[&](Point q) { return c?Point{c->x+(q.x-c->x)*(1-gaps.first),c->y+(q.y-c->y)*(1-gaps.second)}:q; };
    if(!values)return transform(inset(perturb(p)));
    const auto& v=read(transform(perturb(p)));
    const double turn=v.rotation*pi/180,vc=std::cos(turn),vs=std::sin(turn);
    auto q=inset(perturb_with(v,p));
    q={q.x*v.size,q.y*v.size*v.aspect};q.x+=v.shear*q.y;
    return add({q.x*vc-q.y*vs,q.x*vs+q.y*vc},{v.offset_x,v.offset_y});
  };
  // Placed lattice points; Smooth per point also splits each edge while its placed
  // midpoint leaves the chord, so edges bend. Shared edges split alike either way.
  const bool smooth=values&&points->smooth;
  const auto bend=[&](const Polygon& lattice,std::optional<Point> c,std::pair<double,double> gaps,bool closed) {
    Polygon out;
    // Splits while a quarter, half or three quarters of the edge leaves its chord.
    const auto split=[&](auto& self,Point a,Point pa,Point b,Point pb,int depth)->void {
      if(depth>=kPointFieldMaxDepth||std::hypot(pb.x-pa.x,pb.y-pa.y)<=kPointFieldMinSpan)return;
      const auto off=[&](double u) {
        const Point p=place(lerp(a,b,u),c,gaps);
        return std::hypot(p.x-(pa.x+(pb.x-pa.x)*u),p.y-(pa.y+(pb.y-pa.y)*u))>kPointFieldTolerance;
      };
      if(!off(0.5)&&!off(0.25)&&!off(0.75))return;
      const Point m=lerp(a,b,0.5),pm=place(m,c,gaps);
      self(self,a,pa,m,pm,depth+1);out.push_back(pm);self(self,m,pm,b,pb,depth+1);
    };
    Polygon placed;
    for(const auto p:lattice)placed.push_back(place(p,c,gaps));
    for(std::size_t i=0;i<lattice.size();++i) {
      out.push_back(placed[i]);
      const auto next=(i+1)%lattice.size();
      if(smooth&&(closed||next!=0))split(split,lattice[i],placed[i],lattice[next],placed[next],0);
    }
    return out;
  };
  const auto line_edges=[&](const Mesh::Line& line,auto& output) {
    const auto placed=bend(line.points,line.cell_center,gaps_at(line.cell_center),false);
    for(std::size_t i=1;i<placed.size();++i) {
      auto a=placed[i-1],b=placed[i];
      if(g.clip==PatternGridClip::frame) {
        // Liang-Barsky clips open lines without adding a frame edge.
        const auto d=sub(b,a);double lo=0,hi=1;
        const auto clip=[&](double p,double q) {
          if(std::abs(p)<1e-14)return q>=0;
          const double t=q/p;if(p<0)lo=std::max(lo,t);else hi=std::min(hi,t);
          return lo<=hi;
        };
        if(!clip(-d.x,a.x+w)||!clip(d.x,w-a.x)||!clip(-d.y,a.y+h)||!clip(d.y,h-a.y))continue;
        b=add(a,mul(d,hi));a=add(a,mul(d,lo));
      }
      edge(output,a,b);
    }
  };
  const auto append_edges=[&](auto& output) {
    for(auto& [key,group]:output) {
      (void)key;std::ranges::sort(group.spans);
      const auto emit=[&](double a,double b) {
        append(PathVerb::move,add(mul(group.normal,group.distance),mul(group.tangent,a)));
        append(PathVerb::line,add(mul(group.normal,group.distance),mul(group.tangent,b)));
      };
      double low=group.spans.front().first,high=group.spans.front().second;
      for(const auto& [a,b]:group.spans) {
        if(a>high+1e-6) {emit(low,high);low=a;} high=std::max(high,b);
      }
      emit(low,high);
    }
  };
  Polygon clipped, scratch;
  for(std::size_t cell_id=0;cell_id<mesh.cells.size();++cell_id) {
    auto& cell=mesh.cells[cell_id];
    auto& polygon = cell.points;
    if(polygon.size()<3)continue;
    const Point c=center(polygon);
    polygon=bend(polygon,c,gaps_at(c),true);
    unsigned outside=0, common_outside=15;
    for(auto& p:polygon) {
      const unsigned sides=(p.x>w?1u:0u)|(p.x<-w?2u:0u)|(p.y>h?4u:0u)|(p.y<-h?8u:0u);
      outside|=sides;common_outside&=sides;
    }
    // Interior cells need no clipping; a shared outside plane rejects a cell.
    // Boundary cells retain the exact clipping order and reuse two work buffers.
    if(common_outside)continue;
    const Polygon* visible=&polygon;
    if(outside) {
      clip_half_plane(polygon,{1,0},w,clipped);clip_half_plane(clipped,{-1,0},w,scratch);
      clip_half_plane(scratch,{0,1},h,clipped);clip_half_plane(clipped,{0,-1},h,scratch);
      if(scratch.size()<3)continue;
      if(g.clip==PatternGridClip::frame)visible=&scratch;
    }
    const auto& output=*visible;
    if(g.output==PatternGridOutput::cells) {
      const auto first_element = path.elements.size();
      append(PathVerb::move,output.front());
      for(std::size_t i=1;i<output.size();++i)append(PathVerb::line,output[i]);
      path.elements.push_back({PathVerb::close,{}});
      std::map<EdgeKey,EdgeGroup> details;
      for(const auto& line:cell.details)line_edges(line,details);
      append_edges(details);
      if (members) {
        auto group = cell.pattern;
        if (g.index_mode == PatternGridIndex::tile_type) group = cell.type;
        if (g.index_mode == PatternGridIndex::orientation) {
          double angle = std::fmod(cell.orientation, pi);
          if (angle < 0) angle += pi;
          group = static_cast<std::int64_t>(std::floor(angle*g.color_groups/pi+1e-9));
        }
        const auto slot = static_cast<std::uint32_t>((group % g.color_groups + g.color_groups) % g.color_groups);
        members->push_back({first_element, path.elements.size(), slot, g.color_groups,static_cast<std::uint32_t>(cell_id)});
      }
    } else {
      for(std::size_t i=0;i<output.size();++i)edge(edges,output[i],output[(i+1)%output.size()]);
      for(const auto& line:cell.details)line_edges(line,edges);
    }
  }
  for(const auto& line:mesh.lines)line_edges(line,edges);
  append_edges(edges);
  if (members && g.index_mode == PatternGridIndex::sequential)
    for (std::uint32_t i = 0; i < members->size(); ++i) {
      (*members)[i].index = i;
      (*members)[i].count = static_cast<std::uint32_t>(members->size());
    }
  return path;
}
} // namespace vecto::core
