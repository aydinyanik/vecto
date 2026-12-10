#include "packing_collision.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <map>
namespace vecto::core::packing_detail {
RingSet flatten(const DrawItem& item, AffineTransform relative, double cell) {
  RingSet output{{}, item.path ? item.path->fill_rule : FillRule::non_zero};
  const auto bounds_relative = relative;
  const auto rectangle = [&] {
    const auto b = transformed_bounds(item.visual_bounds, bounds_relative);
    output.rings.push_back({{b.x, b.y}, {b.x+b.width,b.y},
                            {b.x+b.width,b.y+b.height}, {b.x,b.y+b.height}});
  };
  if (!item.image_key.empty() || !item.path || item.path->elements.empty()) { rectangle(); return output; }
  // Visible strokes/effects need their full conservative envelope.
  const bool painted_extent = item.stroke.has_value() || !item.appearance_layers.empty() ||
      std::ranges::any_of(item.appearance_program, [](const auto& entry) {
        return entry.kind == AppearanceEntryKind::stroke;
      });
  if (painted_extent || std::ranges::any_of(item.style_program, [](const auto& style) { return !style.effects.empty(); })) { rectangle(); return output; }
  relative = compose(relative, item.world_matrix);
  Point cursor{}, first{};
  std::vector<Point> ring;
  const auto finish = [&] { if (ring.size() > 2) output.rings.push_back(ring); ring.clear(); };
  const auto append = [&](Point point) { ring.push_back(transform_point(relative, point)); };
  std::size_t flattened_points=0;
  for (const auto& e : item.path->elements) {
    if (flattened_points > 20000) { output.rings.clear(); rectangle(); return output; }
    flattened_points += 64;
    if (e.verb == PathVerb::move) { finish(); cursor = first = e.points[0]; append(cursor); }
    else if (e.verb == PathVerb::line) { cursor = e.points[0]; append(cursor); }
    else if (e.verb == PathVerb::close) { cursor = first; finish(); }
    else {
      const Point start = cursor;
      const bool cubic = e.verb == PathVerb::cubic;
      const Point end = e.points[cubic ? 2 : 1];
      const auto a = transform_point(relative, start), b = transform_point(relative, end);
      const int steps = std::clamp(int(std::clamp(std::ceil(std::hypot(b.x-a.x,b.y-a.y)/cell), 8.0, 64.0)), 8, 64);
      for (int i=1; i<=steps; ++i) {
        const double t=double(i)/steps, u=1-t;
        if (cubic) append({u*u*u*start.x+3*u*u*t*e.points[0].x+3*u*t*t*e.points[1].x+t*t*t*end.x,
                           u*u*u*start.y+3*u*u*t*e.points[0].y+3*u*t*t*e.points[1].y+t*t*t*end.y});
        else append({u*u*start.x+2*u*t*e.points[0].x+t*t*end.x,
                     u*u*start.y+2*u*t*e.points[0].y+t*t*end.y});
      }
      cursor=end;
    }
  }
  finish(); return output;
}

Sprite rasterize(const Source& source, AffineTransform transform, double cell,
                 double padding, bool envelope) {
  Sprite result;
  const auto bounds = transformed_bounds(source.bounds, transform);
  if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
      !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
      bounds.width/cell > 1050 || bounds.height/cell > 1050 ||
      std::abs(bounds.x/cell) > 1050 || std::abs(bounds.y/cell) > 1050) return result;
  const int pad = static_cast<int>(std::ceil(padding / (2*cell))) + 1;
  result.left=int(std::floor(bounds.x/cell))-pad;
  result.top=int(std::floor(bounds.y/cell))-pad;
  result.right=int(std::ceil((bounds.x+bounds.width)/cell))+pad;
  result.bottom=int(std::ceil((bounds.y+bounds.height)/cell))+pad;
  if (result.right-result.left > 1100 || result.bottom-result.top > 1100) return result;
  if (envelope) {
    for(int y=result.top;y<=result.bottom;++y) result.spans.push_back({y,result.left,result.right});
    return result;
  }
  std::vector<std::vector<std::pair<int,int>>> rows(result.bottom-result.top+1);
  for (const auto& shape:*source.shapes) {
    std::vector<std::vector<Point>> rings;
    for(const auto& ring:shape.rings) {
      rings.emplace_back();
      for(auto p:ring) { p=transform_point(transform,p); rings.back().push_back({p.x/cell,p.y/cell}); }
    }
    // Bucket each edge only into scanlines it crosses, instead of retesting every
    // glyph edge against every row for each scale/orientation sprite.
    std::vector<std::vector<std::pair<double,int>>> scanlines(rows.size());
    for(const auto& ring:rings)for(std::size_t i=0;i<ring.size();++i) {
      const auto a=ring[i],b=ring[(i+1)%ring.size()];
      const int begin=std::max(result.top+pad,int(std::ceil(std::min(a.y,b.y)-.5)));
      const int end=std::min(result.bottom-pad,int(std::ceil(std::max(a.y,b.y)-.5))-1);
      for(int y=begin;y<=end;++y)
        scanlines[y-result.top].push_back({a.x+(y+.5-a.y)*(b.x-a.x)/(b.y-a.y),b.y>a.y?1:-1});
    }
    for(int y=result.top+pad;y<=result.bottom-pad;++y) {
      auto& crossings=scanlines[y-result.top];
      std::ranges::sort(crossings);
      int winding=0; double start=0;
      for(const auto& [x,direction]:crossings) {
        const bool before=shape.rule==FillRule::even_odd ? (winding%2)!=0 : winding!=0;
        winding+=shape.rule==FillRule::even_odd?1:direction;
        const bool after=shape.rule==FillRule::even_odd ? (winding%2)!=0 : winding!=0;
        if(!before&&after) start=x;
        if(before&&!after) for(int dy=-pad;dy<=pad;++dy)
          rows[y+dy-result.top].push_back({int(std::floor(start))-pad,int(std::ceil(x))+pad});
      }
    }
  }
  for(int y=result.top;y<=result.bottom;++y) {
    auto& intervals=rows[y-result.top];
    if(intervals.empty())continue;
    std::ranges::sort(intervals);
    int left=intervals.front().first,right=intervals.front().second;
    for(const auto& interval:intervals) {
      if(interval.first<=right+1) right=std::max(right,interval.second);
      else { result.spans.push_back({y,left,right}); left=interval.first; right=interval.second; }
    }
    result.spans.push_back({y,left,right});
  }
  return result;
}
}
