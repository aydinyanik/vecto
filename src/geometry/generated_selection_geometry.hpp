#pragma once
#include "vecto/core/generated_selection_outputs.hpp"

#include "vecto/geometry/generate.hpp"
#include "selection_contour_topology.hpp"

#include <cmath>

namespace vecto::geometry {

// Area orders potential containing contours; membership uses nesting rather
// than a shared winding direction (stroke/EvenOdd outputs need not have one).
inline double selection_edge_area(core::Point start, const core::PathElement& e) {
  const auto c=selection_edge_coefficients(start,e);
  double area{};
  for (std::size_t i=0;i<4;++i) for (std::size_t j=1;j<4;++j)
    area += (c[i].x*c[j].y-c[i].y*c[j].x)*double(j)/double(i+j);
  return area*0.5;
}

inline void select_band_boundaries(core::CanonicalPath& path, const core::Uuid& owner) {
  struct Contour { std::size_t first,end; double area; core::Point low,high; };
  std::vector<Contour> contours;
  core::Point current{},start{};
  for (std::size_t i=0;i<path.elements.size();++i) {
    const auto& e=path.elements[i];
    if(e.verb==core::PathVerb::move) {
      if(!contours.empty()) contours.back().end=i;
      contours.push_back({i,path.elements.size(),0,e.points[0],e.points[0]}); current=start=e.points[0];
    } else if(!contours.empty()) {
      auto edge=e;
      if(e.verb==core::PathVerb::close) {edge.verb=core::PathVerb::line;edge.points[0]=start;}
      contours.back().area+=selection_edge_area(current,edge);
      const unsigned points=edge.verb==core::PathVerb::cubic?3:edge.verb==core::PathVerb::quadratic?2:1;
      for(unsigned p=0;p<points;++p) {
        auto& c=contours.back();
        c.low={std::min(c.low.x,edge.points[p].x),std::min(c.low.y,edge.points[p].y)};
        c.high={std::max(c.high.x,edge.points[p].x),std::max(c.high.y,edge.points[p].y)};
      }
      current=edge.points[edge.verb==core::PathVerb::cubic?2:edge.verb==core::PathVerb::quadratic?1:0];
    }
  }
  if(contours.empty()) return;
  for(const auto& c:contours) if(std::abs(c.area)>1e-12) {
    const auto point=path.elements[c.first].points[0];
    std::size_t depth{};
    for(const auto& enclosing:contours)
      if(std::abs(enclosing.area)>std::abs(c.area) &&
          point.x>=enclosing.low.x && point.x<=enclosing.high.x &&
          point.y>=enclosing.low.y && point.y<=enclosing.high.y)
        depth+=selection_contour_contains(path,enclosing.first,enclosing.end,point);
    path.selections.push_back({{owner,depth%2==0?
        "generated/outer_boundary":"generated/inner_boundary"},c.first,c.end});
  }
}

inline void select_generated_output(GeneratePath& output, const core::GenerateModifierIntent& intent) {
  using K=core::GenerateModifierKind;
  core::select_path(output.path,intent.id,"generated/result");
  if(intent.kind==K::path_outline) {
    core::select_path(output.path,intent.id,"generated/contour");
    if(intent.outline_mode==core::OutlineOutputMode::band) {
      core::select_path(output.path,intent.id,"generated/band");
      if (intent.selection_outputs.inner_boundary || intent.selection_outputs.outer_boundary)
        select_band_boundaries(output.path,intent.id);
    }
  } else if(intent.kind==K::extrude) {
    core::select_path(output.path,intent.id,output.role==GenerateRole::secondary?
        "generated/rear":"generated/sides");
  }
  std::erase_if(output.path.selections, [&](const auto& selection) {
    return selection.selection.owner == intent.id && selection.selection.key.starts_with("generated/") &&
        !core::generated_selection_enabled(intent, selection.selection.key);
  });
}

}  // namespace vecto::geometry
