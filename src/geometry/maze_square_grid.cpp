#include "maze_mesh.hpp"
#include "vecto/geometry/grid_split.hpp"

namespace vecto::geometry::maze_detail {
using namespace core;
CanonicalPath rectangle(Rect r) {
  CanonicalPath path;
  path.bounds = r;
  path.elements = {{PathVerb::move, {{{r.x, r.y}, {}, {}}}},
      {PathVerb::line, {{{r.x + r.width, r.y}, {}, {}}}},
      {PathVerb::line, {{{r.x + r.width, r.y + r.height}, {}, {}}}},
      {PathVerb::line, {{{r.x, r.y + r.height}, {}, {}}}}, {PathVerb::close, {}}};
  return path;
}
bool square_cells(Mesh& mesh, std::span<const CanonicalPath> inputs,
    const MazeIntent& intent, std::size_t budget, bool fallback, std::string& error) {
  std::vector<std::shared_ptr<const CanonicalPath>> shapes;
  for (const auto& input : inputs) {
    if (std::ranges::any_of(input.elements, [](const auto& e) { return e.verb == PathVerb::close; }))
      shapes.push_back(std::make_shared<const CanonicalPath>(input));
  }
  fallback = fallback && inputs.empty();
  if (!fallback && shapes.empty()) { error="Maze needs closed input shapes"; return false; }
  std::shared_ptr<const CanonicalPath> shape;
  if (shapes.size() == 1) shape=shapes.front();
  else if (!shapes.empty()) {
    const auto combined=evaluate_boolean_paths(shapes,BooleanMode::union_);
    if (combined.warning || !combined.path) { error="Maze could not combine its input shapes"; return false; }
    shape=combined.path;
  }
  auto bounds=fallback?Rect{-intent.width*.5,-intent.height*.5,intent.width,intent.height}:shape->bounds;
  const double pitch=intent.cell_size;
  const double columns=std::floor(bounds.width/pitch), rows=std::floor(bounds.height/pitch);
  if (columns<1 || rows<1) {error="Maze has no complete cells; reduce Cell Size";return false;}
  const auto limit=std::min<std::size_t>(16384,budget/4);
  if (!std::isfinite(columns*rows) || columns*rows>double(limit)) {
    error="Maze exceeds the cell budget; increase Cell Size (maximum 16,384 cells)";return false;
  }
  bounds.x+=(bounds.width-columns*pitch)*.5;bounds.y+=(bounds.height-rows*pitch)*.5;
  bounds.width=columns*pitch;bounds.height=rows*pitch;mesh.bounds=bounds;
  auto clip=shape?prepare_grid_cell_clipper(*shape,GridSplitOutput::whole_cells,GridSplitFit::fully_inside):GridCellClipper{};
  for (int y=0;y<static_cast<int>(rows);++y) for(int x=0;x<static_cast<int>(columns);++x) {
    const Rect r{bounds.x+x*pitch,bounds.y+y*pitch,pitch,pitch};
    if (clip && clip({rectangle(r),0,0}).elements.empty())continue;
    mesh.cells.push_back({{{r.x,r.y},{r.x+pitch,r.y},{r.x+pitch,r.y+pitch},{r.x,r.y+pitch}},
        {r.x+pitch*.5,r.y+pitch*.5},{}});
  }
  return true;
}
}  // namespace vecto::geometry::maze_detail
