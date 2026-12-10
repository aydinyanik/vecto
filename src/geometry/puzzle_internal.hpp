#pragma once

// Private building blocks of the Puzzle layout (docs/features/generators.md, "Puzzle").
// Everything works on flattened polylines in generator-local coordinates; only the
// finished piece outlines and tabs become canonical paths again.

#include "vecto/geometry/puzzle.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::geometry::puzzle_detail {

using core::Point;
using Polyline = std::vector<Point>;

struct Contour final {
  Polyline points;
  bool closed{};
};

// A flattened filled region. Horizontal bands index the ring segments so that
// containment tests stay cheap for regions with many segments.
struct Region final {
  std::vector<Polyline> rings;
  core::FillRule fill_rule{core::FillRule::non_zero};
  core::Rect bounds{};

  struct SegmentRef final {
    std::uint32_t ring{};
    std::uint32_t index{};
  };
  std::vector<std::vector<SegmentRef>> bands;
  double band_height{};

  [[nodiscard]] bool empty() const noexcept { return rings.empty(); }
};

// ---- Paths and polylines (puzzle_paths.cpp) ----

// Every contour of `path`, curves flattened to within `tolerance`.
[[nodiscard]] std::vector<Contour> flatten_contours(const core::CanonicalPath& path,
                                                    double tolerance);
// Closed contours only, with the path's fill rule, indexed for containment tests.
[[nodiscard]] Region make_region(const core::CanonicalPath& path, double tolerance);
[[nodiscard]] Region make_region(std::vector<Polyline> rings, core::FillRule fill_rule);
[[nodiscard]] bool region_contains(const Region& region, Point point);
[[nodiscard]] std::size_t region_segment_count(const Region& region) noexcept;

// Shoelace area, positive for counter-clockwise rings in y-up space.
[[nodiscard]] double signed_area(std::span<const Point> ring) noexcept;
[[nodiscard]] Point area_centroid(std::span<const Point> ring) noexcept;
[[nodiscard]] bool ring_contains(std::span<const Point> ring, Point point) noexcept;

[[nodiscard]] double polyline_length(std::span<const Point> points, bool closed) noexcept;
// Point at arc length `distance` from the start; closed rings wrap around.
[[nodiscard]] Point point_at_length(std::span<const Point> points, bool closed,
                                    double distance) noexcept;

struct NearestPoint final {
  Point point{};
  std::size_t ring{};
  double parameter{};  // arc length along the ring
  double distance{-1.0};
};
[[nodiscard]] NearestPoint nearest_on_region(const Region& region, Point point) noexcept;

// True when the closed segments ab and cd share any point.
[[nodiscard]] bool segments_touch(Point a, Point b, Point c, Point d) noexcept;
// True when any segment of `a` touches any segment of `b`.
[[nodiscard]] bool polylines_touch(std::span<const Point> a, std::span<const Point> b) noexcept;

[[nodiscard]] core::Rect points_bounds(std::span<const Point> points) noexcept;
[[nodiscard]] bool rects_overlap(core::Rect a, core::Rect b, double margin = 0.0) noexcept;

[[nodiscard]] std::uint64_t mix_hash(std::uint64_t value) noexcept;
[[nodiscard]] std::uint64_t combine_hash(std::uint64_t seed, std::uint64_t value) noexcept;
// Uniform value in [0, 1) from a stable key, the Seed and a channel number.
[[nodiscard]] double unit_random(std::uint64_t key, std::uint32_t seed,
                                 unsigned channel) noexcept;

// ---- Edge geometry with tabs (puzzle_paths.cpp) ----

struct EdgeSegment final {
  bool cubic{};
  Point control1{};
  Point control2{};
  Point end{};
};

struct EdgePath final {
  Point start{};
  std::vector<EdgeSegment> segments;
};

[[nodiscard]] EdgePath polyline_edge_path(std::span<const Point> points);
[[nodiscard]] EdgePath reversed(const EdgePath& path);
// Appends the flattened path, including its start point, to `output`.
void flatten_edge_path(const EdgePath& path, double tolerance, Polyline& output);
void append_cubic_points(Point p0, Point p1, Point p2, Point p3, double tolerance,
                         Polyline& output);

// ---- Planar arrangement (puzzle_arrangement.cpp) ----

enum class EdgeKind : std::uint8_t { outline, cut };
enum class CutClip : std::uint8_t { region, inner };

// Origin tags keep cut identities for stable piece keys and the Flow layout.
inline constexpr std::uint64_t kOriginShift = 56;
enum class OriginTag : std::uint64_t {
  outline = 0,
  vertical = 1,
  horizontal = 2,
  cell_wall = 3,
  cut_line = 4,
  inner_contour = 5,
  border_cut = 6,
};
[[nodiscard]] constexpr std::uint64_t make_origin(OriginTag tag, std::uint64_t index) noexcept {
  return (static_cast<std::uint64_t>(tag) << kOriginShift) |
      (index & ((std::uint64_t{1} << kOriginShift) - 1));
}
[[nodiscard]] constexpr OriginTag origin_tag(std::uint64_t origin) noexcept {
  return static_cast<OriginTag>(origin >> kOriginShift);
}

struct ArrangementInput final {
  Contour contour;
  std::uint64_t origin{};
  EdgeKind kind{EdgeKind::cut};
  CutClip clip{CutClip::region};
};

struct Arrangement final {
  struct Edge final {
    std::uint32_t a{};
    std::uint32_t b{};
    std::uint64_t origin{};
    EdgeKind kind{EdgeKind::cut};
  };
  struct Face final {
    std::vector<std::uint32_t> cycles;  // first half-edge of the outer cycle, then holes
    double area{};
    Point centroid{};
    bool piece{};  // inside the region
  };

  std::vector<Point> vertices;
  std::vector<Edge> edges;
  // Half-edge 2e runs a -> b of edge e, 2e + 1 runs b -> a; faces lie on the left.
  std::vector<std::uint32_t> next;
  std::vector<std::int32_t> face_of;
  std::vector<Face> faces;

  [[nodiscard]] std::uint32_t tail(std::uint32_t half) const noexcept {
    const auto& edge = edges[half / 2];
    return half % 2 == 0 ? edge.a : edge.b;
  }
  [[nodiscard]] std::uint32_t head(std::uint32_t half) const noexcept {
    const auto& edge = edges[half / 2];
    return half % 2 == 0 ? edge.b : edge.a;
  }
  [[nodiscard]] std::size_t piece_count() const noexcept;
};

// Splits all inputs at their crossings, keeps cut edges inside `region` (and inside
// `inner` for CutClip::inner), drops dangling cut ends and traces the faces.
[[nodiscard]] Arrangement build_arrangement(std::span<const ArrangementInput> inputs,
                                            const Region& region, const Region* inner,
                                            double snap);

// Drops the marked edges and any cut ends left dangling, then traces the faces again.
void remove_edges(Arrangement& arrangement, const std::vector<bool>& removed,
                  const Region& region, double snap);

// ---- Cleanup (puzzle_cleanup.cpp) ----

// Merges every piece smaller than `fraction` of the average piece area into the
// neighbor it shares the longest cut with, preferring a neighbor on the same side
// of the inner contour.
void merge_small_pieces(Arrangement& arrangement, const Region& region, const Region* inner,
                        double snap, double fraction);
// Vertices where a layout cut meets the inner contour.
[[nodiscard]] std::vector<Point> inner_contour_hits(const Arrangement& arrangement);
// Keeps points at least `spacing` apart along the inner contour (first one wins).
[[nodiscard]] std::vector<Point> spaced_along(const Region& inner, std::span<const Point> points,
                                              double spacing);

// A point just inside the face, left of its longest edge.
[[nodiscard]] Point face_probe(const Arrangement& arrangement, const Arrangement::Face& face,
                               double snap);

// Maximal runs of edges between vertices whose degree is not two.
struct Chain final {
  std::vector<std::uint32_t> halves;  // forward half-edges in order
  std::int32_t left{-1};
  std::int32_t right{-1};
  std::uint64_t origin{};
  bool outline{};
  bool closed{};
};

struct ChainRef final {
  std::uint32_t chain{};
  bool forward{};
  std::uint32_t position{};
};

struct Chains final {
  std::vector<Chain> chains;
  std::vector<ChainRef> of_half;
};
[[nodiscard]] Chains build_chains(const Arrangement& arrangement);
[[nodiscard]] Polyline chain_points(const Arrangement& arrangement, const Chain& chain);

// Chain references around one cycle of a face, starting at a chain start.
[[nodiscard]] std::vector<ChainRef> cycle_chains(const Arrangement& arrangement,
                                                 const Chains& chains, std::uint32_t first);

// ---- Layouts (puzzle_layouts.cpp, puzzle_flow.cpp) ----

struct LayoutFrame final {
  const Region* region{};  // whole puzzle region
  const Region* layout{};  // region the layout divides (inner contour with a border)
  CutClip clip{CutClip::region};
  double snap{};
  double tolerance{};
};

[[nodiscard]] std::vector<ArrangementInput> grid_lines(const LayoutFrame& frame,
                                                       const core::PuzzleIntent& intent,
                                                       const GenerateEvaluationContext* context);
[[nodiscard]] std::vector<ArrangementInput> irregular_walls(const LayoutFrame& frame,
                                                            const core::PuzzleIntent& intent);
[[nodiscard]] std::vector<ArrangementInput> user_cut_lines(const LayoutFrame& frame,
                                                           const PuzzleLayoutInput& input);

struct FlowResult final {
  std::vector<ArrangementInput> curves;
  std::vector<Point> boundary_ends;  // where the curves meet the layout boundary
};
[[nodiscard]] FlowResult flow_curves(const LayoutFrame& frame, const core::PuzzleIntent& intent,
                                     std::vector<ArrangementInput> lines);

// Border ring cuts from points on the inner contour to the nearest outline point.
[[nodiscard]] std::vector<ArrangementInput> ring_cuts(const Region& region,
                                                      std::span<const Point> starts,
                                                      double border_width, double snap);
[[nodiscard]] std::vector<Point> equal_length_points(const Region& inner, std::uint32_t count);

// A sharp convex corner of the inner contour, where the ring wraps around: the two
// directions continue the contour edges that meet there outward across the ring.
struct RingCorner final {
  Point point{};
  Point continue_incoming{};
  Point continue_outgoing{};
};
[[nodiscard]] std::vector<RingCorner> ring_corners(const Region& inner, double border_width, double snap);
// Two cuts from every corner across the ring to the outline, so each ring corner is its
// own piece instead of one L-shaped piece wrapping around it.
[[nodiscard]] std::vector<ArrangementInput> corner_ring_cuts(const Region& region,
                                                             std::span<const RingCorner> corners,
                                                             double border_width, double snap);

// ---- Tabs (puzzle_tabs.cpp) ----

struct TabContext final {
  const Arrangement* arrangement{};
  const Chains* chains{};
  const core::PuzzleIntent* intent{};
  const PuzzleLayoutInput* input{};
  std::span<const std::uint64_t> face_keys;
  double tolerance{};
  double snap{};
};

// Builds every chain's geometry once; shared edges between two pieces get a tab.
[[nodiscard]] std::vector<EdgePath> build_edge_paths(const TabContext& context);

}  // namespace vecto::geometry::puzzle_detail
