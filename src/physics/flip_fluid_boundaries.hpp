#pragma once
#include "flip_fluid.hpp"
#include <array>
#include <limits>

namespace vecto::physics::flip {
// A vertex follows one native COM (rigid shapes), or one material node (soft
// triangles). All geometry is metric, domain-local, and counter-clockwise.
struct BoundaryVertex { Point position{}; std::size_t body{}; };
struct BoundaryPolygon { std::vector<BoundaryVertex> vertices; };
struct BoundaryBounds { Point low{},high{}; };
struct BoundaryBody {
  Point center{};
  response::Motion velocity{};
  double inverse_mass{}, inverse_inertia{};
};
struct BoundaryTerm { std::size_t body{}; response::Motion jacobian{}; };
struct BoundaryRow {
  std::vector<BoundaryTerm> terms;
  double compliance{}, target{};
  bool unilateral{};
  double lower{-std::numeric_limits<double>::infinity()},upper{std::numeric_limits<double>::infinity()};
  std::optional<std::size_t> friction_normal{};
  double friction{};
};
struct Boundaries {
  std::vector<BoundaryBody> bodies;
  std::vector<BoundaryPolygon> polygons;
  std::vector<BoundaryRow> rows;
};
inline constexpr std::size_t max_boundary_bodies=2048, max_boundary_vertices=65536;
inline constexpr std::size_t max_cached_response_dofs=64;
bool contains(const BoundaryPolygon&,Point,double margin=0);
bool intersects(const BoundaryPolygon&,Point,Point,double& first,double& last);
std::vector<BoundaryPolygon> predict_boundaries(const Boundaries&,double dt);
std::vector<BoundaryBounds> swept_boundary_bounds(std::span<const BoundaryPolygon>,std::span<const BoundaryPolygon>);
bool contains(const BoundaryBounds&,Point,double margin=0);
// Uniform bins over piece bounds. A query returns, in ascending piece order, a
// superset of the pieces whose bounds overlap the query box, so callers keep
// their exact bound tests and piece order while skipping distant pieces.
class BoundaryIndex {
 public:
  BoundaryIndex(std::span<const BoundaryBounds>,double cell);
  void query(Point low,Point high,std::vector<std::uint32_t>& pieces) const;
 private:
  int column(double x) const;
  int row(double y) const;
  Point origin_{};
  double cell_{1};
  int columns_{},rows_{};
  std::vector<std::uint32_t> start_,pieces_;
};
// With `tank`, the result stays inside its walled sides: a particle pushed out of
// a body resting on a tank wall takes the nearest exit inside the tank.
Point sweep_boundaries(Point,Point,std::span<const BoundaryPolygon>,
                        std::span<const BoundaryPolygon>,std::span<const BoundaryBounds>,double epsilon,bool& corrected,
                        const BoundaryIndex* = nullptr,const Settings* tank = nullptr);
// Sparse compliant constraint response; never integrates or mutates native state.
class BoundaryResponse {
 public:
  explicit BoundaryResponse(const Boundaries&);
  std::vector<response::Motion> apply(std::span<const response::Motion>) const;
  std::vector<response::Motion> baseline() const;
  bool refine(std::span<const response::Motion> pressure,double tolerance=1e-8);
  std::size_t friction_updates() const noexcept { return friction_updates_; }
  // Body-space contact solve (used when coupled pivoting stalls): the mobile body
  // axes (empty above max_cached_response_dofs), whether a row is a contact,
  // friction or bounded row, and fixing every such row at a given impulse so the
  // response keeps only the unbounded joint rows.
  const std::vector<std::pair<std::size_t,int>>& mobility_axes() const noexcept { return mobility_axes_; }
  bool limited(std::size_t row) const;
  void fix(std::span<const double> impulses);
 private:
  const Boundaries& input_;
  std::vector<double> diagonal_;
  std::vector<int> state_;
  std::vector<double> fixed_;
  std::array<std::vector<double>,3> bound_points_,bound_residuals_;
  std::size_t bound_history_{};
  std::vector<double> feasible_,lower_,upper_;
  bool contacts_initialized_{};
  std::size_t friction_updates_{};
  std::vector<std::pair<std::size_t,int>> mobility_axes_;
  mutable std::vector<double> mobility_;
  mutable std::vector<int> mobility_state_;
  std::vector<response::Motion> solve(std::vector<response::Motion>,std::vector<double>,std::vector<double>* reactions=nullptr) const;
  void add_fixed(std::vector<response::Motion>&) const;
  void accelerate_bounds(const std::vector<double>& previous);
  std::vector<response::Motion> apply_uncached(std::span<const response::Motion>) const;
};
struct BoundaryResult {
  Result fluid;
  std::vector<response::Motion> impulses;
  std::vector<double> pressure; // time-integrated cell pressure (kg/s) of the accepted solve
};
struct GranularState;
// `granular` carries the active-set (and, for grains, Coulomb stress) warm start of
// a granular or packing liquid domain; null for other liquids.
BoundaryResult step_boundaries(const Settings&,const std::vector<Particle>&,
                               Boundaries&,double dt,std::stop_token={},GranularState* granular=nullptr);
} // namespace vecto::physics::flip
