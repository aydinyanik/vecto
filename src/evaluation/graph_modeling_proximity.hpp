#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/geometry/path_gradient.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

namespace vecto::core {
// One element-view curve: which arc-length table (member) and which contour in it.
struct GraphProximityCurve final {
  std::size_t member{}, contour{};
};

// How a member's contours enclose area for the inside test.
struct GraphProximityMember final {
  FillRule fill_rule{FillRule::non_zero};
  bool filled_region{true};
};

// The nearest point on the curves, in the tables' (owner-local) coordinates.
struct GraphProximityHit final {
  static constexpr auto none = std::numeric_limits<std::size_t>::max();
  Point position, tangent;
  double distance{}, factor{};
  std::size_t curve{none};
};

// One crossing of a ray with the curves, in the tables' (owner-local) coordinates.
struct GraphRayHit final {
  Point position, tangent;
  // Distance from the ray origin along its unit direction.
  double distance{}, factor{};
  std::size_t curve{}, segment{};
};

// A bounds tree over the line and cubic segments of arc-length tables, for nearest-point
// and inside queries against the curves themselves rather than their anchors.
// `tables` must outlive the index. Every query adds its visited nodes and tested segments to
// `work` and fails with `error` once `work` passes `budget`.
class GraphProximityIndex final {
 public:
  GraphProximityIndex(const std::vector<geometry::ArcLengthTable>& tables,
      const std::vector<GraphProximityCurve>& curves, std::vector<GraphProximityMember> members);

  [[nodiscard]] bool empty() const noexcept {
    return root_ == none;
  }
  // `curve` stays `none` when the tables hold no segments.
  [[nodiscard]] GraphProximityHit nearest(Point, std::size_t& work, std::size_t budget, std::string& error) const;
  // Winding test per filled-region member, honoring its fill rule. Open contours are
  // closed by their chord, the way they fill. Centerline members never enclose area.
  [[nodiscard]] bool inside(Point, std::size_t& work, std::size_t budget, std::string& error) const;
  // Crossings of the ray from `origin` along the unit `direction`, farther than `start` and no
  // farther than `reach`, sorted by distance, then curve, then segment. Crossings of one curve
  // closer together than 1e-7 (an anchor shared by two segments, the closed seam) are one hit.
  // A segment lying along the ray has no isolated crossing and is not hit. `nearest_only`
  // returns at most the first hit and skips the tree behind it.
  [[nodiscard]] std::vector<GraphRayHit> ray(Point origin, Point direction, double start, double reach,
      bool nearest_only, std::size_t& work, std::size_t budget, std::string& error) const;

 private:
  static constexpr auto none = std::numeric_limits<std::size_t>::max();
  struct Piece {
    std::array<Point, 4> cubic{};
    Point low, high;
    std::size_t member{}, contour{}, segment{}, curve{};
    bool line{};
    // A closing chord counts for the inside test only.
    bool chord{};
  };
  struct Node {
    Point low, high;
    std::size_t first{}, count{}, left{none}, right{none};
  };

  std::size_t build(std::size_t first, std::size_t end);

  const std::vector<geometry::ArcLengthTable>* tables_{};
  std::vector<GraphProximityMember> members_;
  std::vector<Piece> pieces_;
  std::vector<Node> nodes_;
  std::size_t root_{none};
};
} // namespace vecto::core
