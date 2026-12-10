#include "slice_region_geometry.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include <algorithm>
#include <deque>
#include <limits>
#include <numeric>
#include <set>
#include <stdexcept>
#include <tuple>

namespace vecto::core {
namespace {
using Ring = std::vector<Point>;
double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
Point sub(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Point mix(Point a, Point b, double t) { return {a.x + (b.x-a.x)*t, a.y + (b.y-a.y)*t}; }
struct Moment { double area{}; Point center; };
Moment moment(const Ring& ring) {
  double area = 0; Point center{};
  for (std::size_t i = 0; i < ring.size(); ++i) {
    const auto a = ring[i], b = ring[(i+1)%ring.size()]; const auto w = cross(a,b);
    area += w; center.x += (a.x+b.x)*w; center.y += (a.y+b.y)*w;
  }
  return {std::abs(area)*.5, std::abs(area)>1.e-12 ? Point{center.x/(3*area),center.y/(3*area)} : ring.front()};
}
Rect ring_bounds(const Ring& ring) {
  double x = ring.front().x, y = ring.front().y, right = x, bottom = y;
  for (auto p : ring) { x=std::min(x,p.x); y=std::min(y,p.y); right=std::max(right,p.x); bottom=std::max(bottom,p.y); }
  return {x,y,right-x,bottom-y};
}
CanonicalPath polygon(const Ring& ring) {
  CanonicalPath path;
  if (ring.size()<3) return path;
  path.bounds=ring_bounds(ring);
  for (auto p : ring) path.elements.push_back({path.elements.empty()?PathVerb::move:PathVerb::line,{p}});
  path.elements.push_back({PathVerb::close,{}}); return path;
}
bool inside(Point p, const Ring& ring) {
  bool hit = false;
  for (std::size_t i=0,j=ring.size()-1;i<ring.size();j=i++) {
    const auto a=ring[i], b=ring[j];
    if ((a.y>p.y)!=(b.y>p.y) && p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x) hit=!hit;
  }
  return hit;
}
Ring clip(Ring points, Point normal, double offset) {
  Ring result;
  const auto distance=[&](Point p) {return p.x*normal.x+p.y*normal.y-offset;};
  for (std::size_t i=0;i<points.size();++i) {
    const auto a=points[i], b=points[(i+1)%points.size()];
    const auto da=distance(a), db=distance(b);
    if (da<=0) result.push_back(a);
    if ((da<0 && db>0)||(da>0 && db<0)) result.push_back(mix(a,b,da/(da-db)));
  }
  return result;
}
Ring box(Rect r) { return {{r.x,r.y},{r.x+r.width,r.y},{r.x+r.width,r.y+r.height},{r.x,r.y+r.height}}; }
std::vector<SliceRegion> generated(const SliceSettings& s, Rect frame,
    std::span<const double> columns, std::span<const double> rows) {
  std::vector<SliceRegion> result;
  if (s.mode == SliceMode::grid) {
    const auto edges=[](std::span<const double> weights,double start,double extent) {
      std::vector<double> result{start};double sum=0;
      const double total=std::accumulate(weights.begin(),weights.end(),0.);
      for (double value:weights) {sum+=value;result.push_back(start+extent*sum/total);}
      result.back()=start+extent;return result;
    };
    const auto xs=edges(columns,frame.x,frame.width),ys=edges(rows,frame.y,frame.height);
    for (int y=0;y<s.rows;++y) for (int x=0;x<s.columns;++x) {
      const Rect tile{xs[x],ys[y],xs[x+1]-xs[x],ys[y+1]-ys[y]};
      result.push_back({std::uint32_t(y*s.columns+x),{tile.x+tile.width*.5,tile.y+tile.height*.5},polygon(box(tile))});
    }
  } else {
    // Clip in a translated frame to avoid squared world-coordinate cancellation.
    std::vector<Point> sites;
    for (int i=0;i<s.count;++i) sites.push_back({slice_random(i,s.layout_seed,31)*frame.width,slice_random(i,s.layout_seed,32)*frame.height});
    for (std::uint32_t i=0;i<sites.size();++i) {
      auto ring=box({0,0,frame.width,frame.height});
      for (std::size_t j=0;j<sites.size() && !ring.empty();++j) if (i!=j) {
        const auto n=sub(sites[j],sites[i]);
        ring=clip(std::move(ring),n,(sites[j].x*sites[j].x+sites[j].y*sites[j].y-sites[i].x*sites[i].x-sites[i].y*sites[i].y)*.5);
      }
      if (ring.size()<3) continue;
      for (auto& p : ring) {p.x+=frame.x; p.y+=frame.y;}
      result.push_back({i,moment(ring).center,polygon(ring)});
    }
  }
  return result;
}

// Normalization may reorder contours. Recover identity from the earliest
// contributing authored contour/segment, never from location or output order.
struct SourceEdge { Point a,b; std::uint32_t contour{}, segment{}; };
std::vector<SourceEdge> source_edges(const CanonicalPath& source) {
  std::vector<SourceEdge> result; Point p{}, first{}; std::uint32_t contour{}, ordinal{}, segment{};
  for (std::size_t i=0;i<source.elements.size();++i) {
    const auto& e=source.elements[i];
    if (e.verb==PathVerb::move) {
      p=first=e.points[0]; contour=2166136261u; segment=0;
      const auto id=path_contour_source(source,i);
      if (id.empty()) contour=slice_hash(++ordinal,0,40);
      else for (unsigned char c : id.text()) contour=(contour^c)*16777619u;
      continue;
    }
    const Point end=e.verb==PathVerb::close?first:e.points[e.verb==PathVerb::cubic?2:e.verb==PathVerb::quadratic?1:0];
    auto previous=p;
    const int steps=e.verb==PathVerb::cubic||e.verb==PathVerb::quadratic?32:1;
    for (int k=1;k<=steps;++k) {
      const double t=double(k)/steps;
      Point q=mix(p,end,t);
      if (e.verb==PathVerb::quadratic) q=mix(mix(p,e.points[0],t),mix(e.points[0],end,t),t);
      if (e.verb==PathVerb::cubic) q=mix(mix(mix(p,e.points[0],t),mix(e.points[0],e.points[1],t),t),mix(mix(e.points[0],e.points[1],t),mix(e.points[1],end,t),t),t);
      result.push_back({previous,q,contour,segment}); previous=q;
    }
    p=end; ++segment;
  }
  return result;
}
std::uint32_t region_id(const Ring& ring, const std::vector<SourceEdge>& edges, std::size_t& work) {
  auto key=std::pair{UINT32_MAX,UINT32_MAX};
  for (std::size_t i=0;i<ring.size();++i) {
    const auto p=mix(ring[i],ring[(i+1)%ring.size()],.5); double nearest=std::numeric_limits<double>::infinity();
    std::pair<std::uint32_t,std::uint32_t> candidate=key;
    for (const auto& edge:edges) {
      if (++work>16'000'000) throw std::runtime_error("Custom Curves exceed Slice's region work budget; simplify the source curves");
      const auto d=sub(edge.b,edge.a), v=sub(p,edge.a);
      const double t=std::clamp((v.x*d.x+v.y*d.y)/std::max(d.x*d.x+d.y*d.y,1.e-24),0.,1.);
      const auto delta=sub(p,mix(edge.a,edge.b,t)); const double distance=delta.x*delta.x+delta.y*delta.y;
      if (distance<nearest) {nearest=distance; candidate={edge.contour,edge.segment};}
    }
    key=std::min(key,candidate);
  }
  return slice_hash(key.first,key.second,41);
}
std::vector<SliceRegion> custom(const CanonicalPath& source) {
  if (source.elements.size()>4096) throw std::runtime_error("Custom Curves exceed Slice's 4,096-element budget");
  // Open curves are ignored, rather than implicitly closing them during PathOps.
  CanonicalPath closed; closed.fill_rule=source.fill_rule; closed.bounds=source.bounds;
  std::size_t start=0;
  for (std::size_t i=0;i<source.elements.size();++i) {
    if (source.elements[i].verb==PathVerb::move) start=i;
    if (source.elements[i].verb!=PathVerb::close) continue;
    const auto first=closed.elements.size();
    closed.elements.insert(closed.elements.end(),source.elements.begin()+start,source.elements.begin()+i+1);
    closed.contour_sources.push_back({path_contour_source(source,start),first,closed.elements.size()});
  }
  if (closed.elements.empty()) return {};
  const auto normalized=normalize_canonical_fill(closed);
  if (!normalized.path) throw std::runtime_error("Slice could not resolve the Custom Curves fill");
  std::vector<CanonicalPath> contours;
  for (const auto& e:normalized.path->elements) {
    if (e.verb==PathVerb::move) contours.emplace_back();
    if (!contours.empty()) contours.back().elements.push_back(e);
  }
  const auto rings=geometry::flatten_collision_boundaries(*normalized.path,
      std::max({source.bounds.width,source.bounds.height,1.})/4096.);
  if (rings.size()!=contours.size() || rings.size()>1024) throw std::runtime_error("Slice could not resolve bounded closed regions");
  std::vector<Moment> moments; for (const auto& ring:rings) moments.push_back(moment(ring));
  std::vector<int> parents(rings.size(),-1),depth(rings.size());
  for (std::size_t i=0;i<rings.size();++i) for (std::size_t j=0;j<rings.size();++j)
    if (i!=j && moments[j].area>moments[i].area && inside(rings[i].front(),rings[j]) &&
        (parents[i]<0 || moments[j].area<moments[parents[i]].area)) parents[i]=int(j);
  for (std::size_t i=0;i<rings.size();++i) for (int p=parents[i];p>=0;p=parents[p]) ++depth[i];
  const auto edges=source_edges(closed); std::size_t work{}; std::set<std::uint32_t> used;
  std::vector<SliceRegion> result;
  for (std::size_t i=0;i<rings.size();++i) if (depth[i]%2==0) {
    SliceRegion region; region.boundary=std::move(contours[i]); region.boundary.bounds=ring_bounds(rings[i]);
    double area=moments[i].area;
    Point weighted{moments[i].center.x*area,moments[i].center.y*area};
    for (std::size_t j=0;j<rings.size();++j) if (parents[j]==int(i)) {
      region.boundary.elements.insert(region.boundary.elements.end(),contours[j].elements.begin(),contours[j].elements.end());
      area-=moments[j].area; weighted.x-=moments[j].center.x*moments[j].area; weighted.y-=moments[j].center.y*moments[j].area;
    }
    region.centroid=area>1.e-12?Point{weighted.x/area,weighted.y/area}:moments[i].center;
    region.id=region_id(rings[i],edges,work);
    for (std::uint32_t salt=1;!used.insert(region.id).second;++salt) region.id=slice_hash(region.id,salt,42);
    result.push_back(std::move(region));
  }
  if (result.size()>512) throw std::runtime_error("Custom Curves exceed Slice's 512-region budget");
  std::ranges::sort(result,{},&SliceRegion::id); // Stable Index Field ordering.
  return result;
}
std::vector<SliceRegion> pattern_regions(const CanonicalPath& source, std::span<const PatternGridCell> cells) {
  if (source.elements.size()>4096) throw std::runtime_error("Custom Curves exceed Slice's 4,096-element budget");
  if (cells.size()>512) throw std::runtime_error("Custom Curves exceed Slice's 512-region budget");
  std::vector<SliceRegion> result;
  for (std::size_t i=0;i<cells.size();++i) {
    Ring ring;
    // Each generated member starts with its closed polygon. Ignore optional
    // open detail lines, and never normalize adjoining members together.
    for (auto j=cells[i].first;j<cells[i].end;++j) {
      const auto& element=source.elements[j];
      if (element.verb==PathVerb::close) break;
      ring.push_back(element.points[0]);
    }
    if (ring.size()<3) continue;
    const auto center=moment(ring);
    if (center.area<=1.e-12) continue;
    auto boundary=polygon(ring); boundary.fill_rule=source.fill_rule;
    // Retain the logical member even if changing gaps removes earlier edge cells.
    result.push_back({cells[i].id,center.center,std::move(boundary)});
  }
  return result;
}
struct CacheEntry {
  SliceMode mode; int columns,rows,count,seed; Rect frame;
  std::optional<CanonicalPath> source;
  std::vector<PatternGridCell> cells;
  std::vector<double> columns_weights,rows_weights;
  std::shared_ptr<const std::vector<SliceRegion>> regions;
  std::optional<std::string> warning;
};
} // namespace

std::vector<double> slice_grid_weights(const SliceSettings& s,bool columns) {
  std::vector<double> result(columns?s.columns:s.rows);
  const double variation=columns?s.column_variation:s.row_variation;
  for (std::uint32_t i=0;i<result.size();++i)
    result[i]=std::max(.001,1+variation*(2*slice_random(i,s.layout_seed,columns?61:62)-1));
  return result;
}
std::shared_ptr<const std::vector<SliceRegion>> make_slice_regions(const SliceSettings& s,
    Rect frame, const std::optional<CanonicalPath>& source, std::optional<std::string>& warning,
    std::span<const PatternGridCell> cells,std::span<const double> column_weights,std::span<const double> row_weights) {
  // Eight bounded disposable layouts per evaluator thread. Transform/color/Field
  // animation reuses topology; no per-frame history or renderer resources retained.
  static thread_local std::deque<CacheEntry> cache;
  const int columns=s.mode==SliceMode::grid?s.columns:0,rows=s.mode==SliceMode::grid?s.rows:0;
  const int count=s.mode==SliceMode::voronoi?s.count:0,seed=s.mode==SliceMode::voronoi?s.layout_seed:0;
  std::vector<double> default_columns,default_rows;
  if (s.mode==SliceMode::grid) {
    const auto defaults=[&](bool columns) {
      auto weights=slice_grid_weights(s,columns);
      for (auto& weight:weights) weight=1+(weight-1)*s.strength;
      return weights;
    };
    if (column_weights.empty()) {default_columns=defaults(true);column_weights=default_columns;}
    if (row_weights.empty()) {default_rows=defaults(false);row_weights=default_rows;}
  }
  for (const auto& e:cache) if (e.mode==s.mode && e.columns==columns && e.rows==rows && e.count==count && e.seed==seed && e.frame==frame && e.source==source &&
      std::ranges::equal(e.cells,cells,[](const auto& a,const auto& b) {return a.first==b.first && a.end==b.end && a.id==b.id;}) &&
      std::ranges::equal(e.columns_weights,column_weights) && std::ranges::equal(e.rows_weights,row_weights)) {
    warning=e.warning; return e.regions;
  }
  std::vector<SliceRegion> regions; warning.reset();
  try {
    if (s.mode==SliceMode::custom) {
      if (source) regions=cells.empty()?custom(*source):pattern_regions(*source,cells);
      if (regions.empty()) warning="Slice Custom Curves needs a reference containing closed filled regions";
    } else if (!frame.empty()) regions=generated(s,frame,column_weights,row_weights);
  } catch (const std::exception& error) {warning=error.what();}
  auto result=std::make_shared<const std::vector<SliceRegion>>(std::move(regions));
  if (cache.size()==8) cache.pop_front();
  // Oversized authored inputs are not retained in a disposable cache.
  if (!source || source->elements.size()<=4096)
    cache.push_back({s.mode,columns,rows,count,seed,frame,source,{cells.begin(),cells.end()},
        {column_weights.begin(),column_weights.end()},{row_weights.begin(),row_weights.end()},result,warning});
  return result;
}
} // namespace vecto::core
