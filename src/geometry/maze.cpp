#include "maze_mesh.hpp"
#include <limits>

namespace vecto::geometry {
namespace {
using namespace core;
using namespace maze_detail;
int boundary_cell(const Mesh& mesh,int edge) {return std::max(mesh.edges[edge].left,mesh.edges[edge].right);}
double edge_width(const Mesh& mesh,int index) {
  if(mesh.opening_widths[index]>0)return mesh.opening_widths[index];
  const auto& edge=mesh.edges[index];return std::hypot(edge.a.x-edge.b.x,edge.a.y-edge.b.y);
}
std::vector<int> opening_boundaries(const Mesh& mesh,const std::vector<int>& cells,const std::vector<int>& boundary) {
  if(boundary.empty())return {};
  // Frame clipping can leave arbitrarily short exterior edges. Judge those
  // against typical shared walls in this component, rather than screen pixels.
  std::vector<double> widths;
  for(const int cell:cells)for(const int edge:mesh.cells[cell].edges)
    if(mesh.edges[edge].left==cell && mesh.edges[edge].right>=0)widths.push_back(edge_width(mesh,edge));
  if(widths.empty())return boundary;
  const auto middle=widths.begin()+widths.size()/2;
  std::nth_element(widths.begin(),middle,widths.end());
  int widest=boundary.front();
  for(const int edge:boundary)if(edge_width(mesh,edge)>edge_width(mesh,widest))widest=edge;
  double other_width{};
  for(const int edge:boundary)if(boundary_cell(mesh,edge)!=boundary_cell(mesh,widest))
    other_width=std::max(other_width,edge_width(mesh,edge));
  // Keep two distinct entrance/exit rooms available even when every boundary
  // side is shorter than the interior walls. Never open an additional wall.
  const double minimum=std::min(*middle*.5,other_width);
  std::vector<int> result;
  for(const int edge:boundary)if(edge_width(mesh,edge)+mesh.tolerance>=minimum)result.push_back(edge);
  return result;
}
int farthest(const Mesh& mesh,const Tree& tree,int start,const std::vector<int>& boundary) {
  std::vector<int> distance(tree.size(),-1),queue{start};distance[start]=0;
  for(std::size_t i=0;i<queue.size();++i)
    for(const int next:tree[queue[i]])if(distance[next]<0) {distance[next]=distance[queue[i]]+1;queue.push_back(next);}
  int result=boundary.front();
  for(const int edge:boundary) {
    const int candidate=distance[boundary_cell(mesh,edge)],best=distance[boundary_cell(mesh,result)];
    if(candidate>best || (candidate==best && edge_width(mesh,edge)>edge_width(mesh,result)))result=edge;
  }
  return result;
}
int endpoint_hole(const Mesh& mesh,Point p) {
  // A nested island is maze space, not part of the surrounding empty chamber.
  for(const auto& cell:mesh.cells)if(contains_point(cell.polygon,p))return -1;
  for(std::size_t i=0;i<mesh.contours.size();++i)
    if(!mesh.contours[i].outside && contains_point(mesh.contours[i].polygon,p))return static_cast<int>(i);
  return -1;
}
std::pair<int,int> openings(const Mesh& mesh,const Tree& tree,const std::vector<int>& boundary,
    const std::vector<int>& end_boundary,const MazeIntent& intent) {
  if(intent.automatic_openings) {
    const int first=farthest(mesh,tree,boundary_cell(mesh,boundary.front()),boundary);
    int last=farthest(mesh,tree,boundary_cell(mesh,first),boundary);
    if(first==last) {
      const auto a=midpoint(mesh.edges[first]);double distance=-1;
      for(const int edge:boundary)if(edge!=first) {
        const auto b=midpoint(mesh.edges[edge]);const double d=std::hypot(b.x-a.x,b.y-a.y);
        if(d>distance) {last=edge;distance=d;}
      }
    }
    return {first,last};
  }
  const auto nearest=[&](const std::vector<int>& candidates,Point p,int excluded,int excluded_edge) {
    int result=-1;double distance=std::numeric_limits<double>::infinity();
    for(const int edge:candidates) {
      if(boundary_cell(mesh,edge)==excluded || edge==excluded_edge)continue;
      const auto q=midpoint(mesh.edges[edge]);const double d=std::hypot(q.x-p.x,q.y-p.y);
      if(result<0 || d<distance || (d==distance && edge_width(mesh,edge)>edge_width(mesh,result))) {result=edge;distance=d;}
    }
    return result;
  };
  const int first=nearest(boundary,{intent.entrance_x,intent.entrance_y},-1,-1);
  int last=nearest(end_boundary,{intent.exit_x,intent.exit_y},boundary_cell(mesh,first),first);
  if(last<0)last=nearest(end_boundary,{intent.exit_x,intent.exit_y},-1,first);
  return {first,last<0?first:last};
}
std::vector<int> route(const Mesh& mesh,const Tree& tree,int entrance,int exit) {
  const int start=boundary_cell(mesh,entrance),end=boundary_cell(mesh,exit);
  std::vector<int> parent(tree.size(),-1),queue{start};parent[start]=start;
  for(std::size_t i=0;i<queue.size();++i)
    for(const int next:tree[queue[i]])if(parent[next]<0) {parent[next]=queue[i];queue.push_back(next);}
  std::vector<int> result{end};
  while(result.back()!=start)result.push_back(parent[result.back()]);
  std::ranges::reverse(result);return result;
}
int portal(const Mesh& mesh,int a,int b) {
  int result=-1;double longest{};
  for(const int index:mesh.cells[a].edges) {
    const auto& edge=mesh.edges[index];
    if((edge.left!=a || edge.right!=b) && (edge.left!=b || edge.right!=a))continue;
    const double length=std::hypot(edge.a.x-edge.b.x,edge.a.y-edge.b.y);
    if(length>longest) {longest=length;result=index;}
  }
  return result;
}
}  // namespace
GenerateResult evaluate_maze(std::span<const CanonicalPath> inputs,const MazeIntent& intent,
    std::size_t segment_budget,bool rectangle_fallback,std::span<const CanonicalPath> cutters,bool retain_solution) {
  GenerateResult result;result.valid_empty=true;
  const auto fail=[&](std::string message){result.paths.clear();result.warning=std::move(message);return result;};
  if(!valid_maze_intent(intent))return fail("Invalid Maze parameters");
  Mesh mesh;std::string error;
  const bool squares=intent.layout==MazeLayout::square_grid || (inputs.empty() && rectangle_fallback);
  if(squares ? !square_cells(mesh,inputs,intent,segment_budget,rectangle_fallback,error) : !input_cells(mesh,inputs,error))return fail(error);
  if(!cut_cells(mesh,cutters,intent.cut_mode,error))return fail(error);
  if(mesh.cells.empty())return result;
  if(!build_mesh(mesh,error))return fail(error);
  if(mesh.edges.size()>segment_budget/2)return fail("Maze exceeds the output segment budget");
  Random random(intent.seed);std::size_t walk_budget=20'000'000;
  CanonicalPath walls,solution;walls.bounds=solution.bounds=mesh.bounds;
  std::vector<bool> removed(mesh.edges.size());
  const Point start_point{intent.entrance_x,intent.entrance_y},end_point{intent.exit_x,intent.exit_y};
  const int start_hole=intent.automatic_openings?-1:endpoint_hole(mesh,start_point);
  const int end_hole=intent.automatic_openings?-1:endpoint_hole(mesh,end_point);
  bool solved{};
  for(std::size_t component=0;component<mesh.components.size();++component) {
    const auto& cells=mesh.components[component];const auto& outside=mesh.boundaries[component];
    if(outside.size()<2)continue;
    const auto endpoint_boundary=[&](int hole) {
      if(hole<0)return opening_boundaries(mesh,cells,outside);
      std::vector<int> candidates;
      for(const int edge:mesh.contours[hole].openings)
        if(std::ranges::find(cells,boundary_cell(mesh,edge))!=cells.end())candidates.push_back(edge);
      return opening_boundaries(mesh,cells,candidates);
    };
    const auto boundary=endpoint_boundary(start_hole),end_boundary=endpoint_boundary(end_hole);
    if(boundary.empty() || end_boundary.empty())continue;
    Tree best;std::vector<int> winning;int entrance{},exit{};double best_width{};
    // Multiple deterministic candidates favor long winding routes without
    // changing the selected algorithm. Automatic endpoints maximize tree distance
    // among wide-enough exterior walls, preferring wider openings on equal routes.
    const int attempts=intent.algorithm==MazeAlgorithm::recursive_backtracker?8:1;
    for(int attempt=0;attempt<attempts;++attempt) {
      Tree tree;
      if(!carve(mesh.neighbors,cells,intent.algorithm,random,walk_budget,tree))
        return fail("Maze random-walk budget reached; increase Cell Size or choose Recursive Backtracker");
      const auto [first,last]=openings(mesh,tree,boundary,end_boundary,intent);
      auto candidate=route(mesh,tree,first,last);
      const double width=std::min(edge_width(mesh,first),edge_width(mesh,last));
      if(candidate.size()>winning.size() || (candidate.size()==winning.size() && width>best_width)) {
        best=std::move(tree);winning=std::move(candidate);entrance=first;exit=last;best_width=width;
      }
    }
    if(winning.empty() || entrance==exit)continue;
    solved=true;
    for(const int edge:mesh.opening_edges[entrance])removed[edge]=true;
    for(const int edge:mesh.opening_edges[exit])removed[edge]=true;
    // Carve the entire shared wall, including every span of a polygonal side.
    // The portal midpoint below positions only the solution line, never a notch.
    for(const int cell:cells)for(const int index:mesh.cells[cell].edges) {
      const auto& edge=mesh.edges[index];
      if(edge.left==cell && edge.right>=0 &&
          std::ranges::find(best[cell],edge.right)!=best[cell].end())removed[index]=true;
    }
    CanonicalPath component_path;std::vector<int> point_cells{winning.front()};
    Point previous=midpoint(mesh.edges[entrance]);component_path.elements.push_back({PathVerb::move,{{previous,{},{}}}});
    for(std::size_t i=0;i<winning.size();++i) {
      const int next=i+1==winning.size()?exit:portal(mesh,winning[i],winning[i+1]);
      const auto point=midpoint(mesh.edges[next]);
      if(!append_cell_route(component_path,mesh.cells[winning[i]],previous,point))return fail("Maze could not route through a concave input cell");
      point_cells.resize(component_path.elements.size(),winning[i]);
      previous=point;
    }
    if(!squares || !cutters.empty())smooth_route(component_path,mesh,point_cells,removed,intent.solution_smoothing);
    if(start_hole>=0) {
      CanonicalPath connector;
      connector.elements.push_back({PathVerb::move,{{start_point,{},{}}}});
      if(!append_hole_route(connector,mesh,start_hole,start_point,midpoint(mesh.edges[entrance])))
        return fail("Maze could not connect the Start point through its hole");
      connector.elements.insert(connector.elements.end(),component_path.elements.begin()+1,component_path.elements.end());
      component_path=std::move(connector);
    }
    if(end_hole>=0 && !append_hole_route(component_path,mesh,end_hole,midpoint(mesh.edges[exit]),end_point))
      return fail("Maze could not connect the End point through its hole");
    solution.elements.insert(solution.elements.end(),component_path.elements.begin(),component_path.elements.end());
  }
  if(!solved)return fail("Maze needs adjoining cells; reduce Cell Size or use a gap-free input tile layout");
  clean_border_walls(mesh,removed,intent.border_stub_length);
  for(std::size_t i=0;i<mesh.edges.size();++i)if(!removed[i]) {
    walls.elements.push_back({PathVerb::move,{{mesh.edges[i].a,{},{}}}});
    walls.elements.push_back({PathVerb::line,{{mesh.edges[i].b,{},{}}}});
  }
  if(walls.elements.size()/2+solution.elements.size()>segment_budget)return fail("Maze exceeds the output segment budget");
  result.paths.emplace_back(std::move(walls),GenerateRole::primary);
  if((intent.show_solution || retain_solution) && !solution.elements.empty())result.paths.emplace_back(std::move(solution),GenerateRole::secondary);
  return result;
}
}  // namespace vecto::geometry
