#pragma once
#include "graph_modeling_geometry.hpp"

#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace vecto::core {
// k-d tree over the points of one element view, in owner-local coordinates.
// Shared by Sample Nearest, Points in Radius and Connect Neighbors. Every visited
// tree node costs one step of the consumer view's shared query-step budget.
class GraphPointIndex final {
public:
  static constexpr auto none = std::numeric_limits<std::size_t>::max();

  struct Neighbors final {
    std::size_t count{};
    std::size_t nearest{none};
    double distance{};
  };

  // Receives a source point index and its squared distance to the query position.
  using Visitor = std::function<void(std::size_t point, double squared_distance)>;

  explicit GraphPointIndex(const GraphElementView& view);

  [[nodiscard]] const std::vector<Point>& points() const noexcept { return points_; }

  // Nearest point and its distance. Equal distances select the lowest point index.
  [[nodiscard]] std::pair<std::size_t, double> find(Point position, const GraphElementView& consumer,
      std::string& error) const;

  // Visits every point whose distance to `position` is at most `radius`, in tree order.
  void within(Point position, double radius, const GraphElementView& consumer, std::string& error,
      const Visitor& visit) const;

  // Counts the points within `radius`, skipping `ignored`, and reports the nearest of them.
  // Equal distances select the lowest point index.
  [[nodiscard]] Neighbors neighbors(Point position, double radius, std::size_t ignored,
      const GraphElementView& consumer, std::string& error) const;

private:
  struct Node final {
    std::size_t point{}, lower{}, upper{}, minimum{};
    bool y{};
  };

  std::vector<Point> points_;
  std::vector<Node> nodes_;
  std::size_t root_{none};
};

// Connect Neighbors: one two-point line per pair of source points within Radius, where
// either point counts the other among its nearest Max Connections.
[[nodiscard]] GraphGeometryPtr graph_connect_neighbors(const std::vector<GraphValue>& args, std::string& error);
} // namespace vecto::core
