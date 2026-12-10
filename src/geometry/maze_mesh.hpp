#pragma once
#include "maze_algorithms.hpp"
#include "point_math.hpp"
#include "vecto/geometry/maze.hpp"

namespace vecto::geometry::maze_detail {
using core::Point;
struct Cell { std::vector<Point> polygon; Point center; std::vector<int> edges; };
struct Edge { Point a, b; int left{-1}, right{-1}; bool outside{}; };
struct Boundary { std::vector<Point> polygon; std::vector<int> openings; bool outside{}; };
struct Mesh {
  core::Rect bounds;
  double tolerance{1e-6};
  std::vector<Cell> cells;
  std::vector<Edge> edges;
  std::vector<Neighbors> neighbors;
  std::vector<std::vector<int>> components, boundaries;
  std::vector<Boundary> contours;
  // A curved exterior side may contain many flattened segments. Only its
  // representative edge is an opening candidate; carving removes the full side.
  std::vector<std::vector<int>> opening_edges;
  std::vector<double> opening_widths;
  std::vector<Point> cutter_vertices;
};
using point_math::midpoint;
inline Point midpoint(const Edge& e) { return midpoint(e.a,e.b); }
using point_math::orientation;
core::CanonicalPath rectangle(core::Rect r);
bool build_mesh(Mesh& mesh, std::string& error);
bool input_cells(Mesh& mesh, std::span<const core::CanonicalPath> inputs, std::string& error);
bool square_cells(Mesh& mesh, std::span<const core::CanonicalPath> inputs,
    const core::MazeIntent& intent, std::size_t budget, bool fallback, std::string& error);
bool append_cell_route(core::CanonicalPath& output, const Cell& cell, Point entrance, Point exit);
bool append_hole_route(core::CanonicalPath& output, const Mesh&, int contour, Point entrance, Point exit);
bool contains_point(const std::vector<Point>& polygon, Point point);
bool cut_cells(Mesh&, std::span<const core::CanonicalPath>, core::MazeCutMode, std::string&);
void smooth_route(core::CanonicalPath&, const Mesh&, const std::vector<int>& point_cells,
    const std::vector<bool>& removed, double amount);
void clean_border_walls(const Mesh&, std::vector<bool>& removed, double stub_length);
}  // namespace vecto::geometry::maze_detail
