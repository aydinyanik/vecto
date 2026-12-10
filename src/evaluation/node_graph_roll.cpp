#include "vecto/core/node_graph_roll.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {
constexpr std::size_t kCurveSteps = 12, kMaxSteps = 40000, kBuckets = 512;
constexpr double kStepDegrees = .5;

// Outline polylines of every member, in owner-local space.
std::vector<std::vector<Point>> outlines(const GraphGeometry& geometry, const AffineTransform& to_space) {
  std::vector<std::vector<Point>> result;
  for (const auto& member : geometry.members) {
    if (!member.path) continue;
    const auto matrix = compose(to_space, member.local_matrix);
    const auto at = [&](Point p) { return transform_point(matrix, p); };
    Point start{}, current{};
    for (const auto& element : member.path->elements) {
      switch (element.verb) {
        case PathVerb::move: result.push_back({at(element.points[0])}); start = current = element.points[0]; break;
        case PathVerb::line: if (!result.empty()) result.back().push_back(at(element.points[0])); current = element.points[0]; break;
        case PathVerb::quadratic: case PathVerb::cubic: {
          const bool cubic = element.verb == PathVerb::cubic;
          const auto end = cubic ? element.points[2] : element.points[1];
          for (std::size_t i = 1; i <= kCurveSteps && !result.empty(); ++i) {
            const double t = double(i) / kCurveSteps, u = 1 - t;
            const auto& p = element.points;
            const Point q = cubic
                ? Point{u * u * u * current.x + 3 * u * u * t * p[0].x + 3 * u * t * t * p[1].x + t * t * t * p[2].x,
                        u * u * u * current.y + 3 * u * u * t * p[0].y + 3 * u * t * t * p[1].y + t * t * t * p[2].y}
                : Point{u * u * current.x + 2 * u * t * p[0].x + t * t * p[1].x, u * u * current.y + 2 * u * t * p[0].y + t * t * p[1].y};
            result.back().push_back(at(q));
          }
          current = end; break;
        }
        case PathVerb::close: if (!result.empty()) result.back().push_back(at(start)); current = start; break;
      }
    }
  }
  std::erase_if(result, [](const auto& line) { return line.empty(); });
  return result;
}

// The top of the ground (smallest Y, since canvas Y grows downward) at any X.
class Ground final {
 public:
  explicit Ground(const std::vector<std::vector<Point>>& lines) {
    for (const auto& line : lines) for (std::size_t i = 1; i < line.size(); ++i)
      if (line[i - 1].x != line[i].x) segments_.push_back({line[i - 1], line[i]});
    if (segments_.empty()) return;
    low_ = std::numeric_limits<double>::max(); double high = -low_;
    for (const auto& [a, b] : segments_) { low_ = std::min({low_, a.x, b.x}); high = std::max({high, a.x, b.x}); }
    width_ = std::max(1e-9, (high - low_) / kBuckets);
    for (std::size_t s = 0; s < segments_.size(); ++s) {
      const auto [a, b] = segments_[s];
      for (auto i = bucket(std::min(a.x, b.x)); i <= bucket(std::max(a.x, b.x)); ++i) buckets_[i].push_back(s);
    }
  }
  [[nodiscard]] std::optional<double> top(double x) const {
    if (segments_.empty() || x < low_ || x > low_ + width_ * kBuckets) return {};
    std::optional<double> best;
    for (const auto s : buckets_[bucket(x)]) {
      const auto [a, b] = segments_[s];
      if (x < std::min(a.x, b.x) || x > std::max(a.x, b.x)) continue;
      const double y = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
      if (!best || y < *best) best = y;
    }
    return best;
  }
 private:
  [[nodiscard]] std::size_t bucket(double x) const {
    return std::min<std::size_t>(kBuckets - 1, static_cast<std::size_t>(std::max(0., (x - low_) / width_)));
  }
  std::vector<std::pair<Point, Point>> segments_;
  std::array<std::vector<std::size_t>, kBuckets> buckets_;
  double low_{}, width_{1};
};
} // namespace

std::vector<GraphWriteProperty> graph_roll_outputs() {
  using T = AnimationValueType;
  return {{"position", "Position", -100000, 100000, T::number, "position.y", "Roll"},
          {"rotation", "Rotation", -1000000, 1000000, T::number, {}, "Roll"}};
}

std::optional<GraphRollResult> graph_roll_on_surface(const GraphGeometry& shape, const GraphGeometry& ground,
    const TransformIntent& owner, Point position, double start_x, double start_rotation, std::string& error) {
  const auto fail = [&](std::string text) -> std::optional<GraphRollResult> { error = std::move(text); return {}; };
  if (!std::isfinite(position.x) || !std::isfinite(start_x) || !std::isfinite(start_rotation)) return fail("Roll inputs must be finite.");
  // Shape points stay local; the ground moves into the owner's parent space.
  std::vector<Point> points;
  for (const auto& line : outlines(shape, {})) points.insert(points.end(), line.begin(), line.end());
  const Ground floor(outlines(ground, affine_from(owner)));
  if (points.empty()) return fail("Roll on Surface needs an object with an outline.");
  auto pose = owner; pose.affine.reset();
  const auto place = [&](Point at, double rotation) { pose.position = at; pose.rotation = rotation; return affine_from(pose); };
  // Settle at X: the lowest Y where no outline point is below the ground.
  // Returns the settled position and the contact point (front-most on ties).
  const double direction = position.x >= start_x ? 1. : -1.;
  const auto settle = [&](double x, double rotation) -> std::optional<std::pair<Point, Point>> {
    const auto matrix = place({x, 0}, rotation);
    std::optional<double> lift; Point contact{};
    for (const auto& local : points) {
      const auto p = transform_point(matrix, local);
      const auto top = floor.top(p.x);
      if (!top) continue;
      const double gap = *top - p.y;
      if (!lift || gap < *lift - 1e-9 || (std::abs(gap - *lift) <= 1e-9 && p.x * direction > contact.x * direction)) {
        lift = gap; contact = p;
      }
    }
    if (!lift) return {};
    return std::pair{Point{x, *lift}, Point{contact.x, contact.y + *lift}};
  };
  auto state = settle(start_x, start_rotation);
  if (!state) return fail("Roll on Surface: the object is not above the picked ground.");
  double rotation = start_rotation;
  // A pure rotation in the transform's own convention, used to pivot about contacts.
  TransformIntent turn; turn.rotation = kStepDegrees * direction;
  const auto step = affine_from(turn);
  for (std::size_t i = 0; i < kMaxSteps; ++i) {
    if ((position.x - state->first.x) * direction <= 0) break;
    const auto [center, contact] = *state;
    const auto offset = transform_point(step, {center.x - contact.x, center.y - contact.y});
    const auto next = settle(contact.x + offset.x, rotation + turn.rotation);
    if (!next || (next->first.x - center.x) * direction <= 0) return fail("Roll on Surface: the object left the ground or cannot roll further.");
    if ((position.x - next->first.x) * direction <= 0) {
      // Interpolate the final partial step so the result tracks Position exactly.
      const double t = (position.x - center.x) / (next->first.x - center.x);
      const auto exact = settle(position.x, rotation + turn.rotation * t);
      if (!exact) return fail("Roll on Surface: the object left the ground.");
      return GraphRollResult{exact->first, rotation + turn.rotation * t};
    }
    state = next; rotation += turn.rotation;
  }
  if ((position.x - state->first.x) * direction > 0) return fail("Roll on Surface: travel exceeds the step budget.");
  return GraphRollResult{state->first, rotation};
}
} // namespace vecto::core
