#include "vecto/geometry/speed_lines_layout.hpp"
#include <algorithm>
#include <array>
#include <tuple>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace vecto::geometry {
namespace {
using core::Point;
using core::SpeedLinesGrowFrom;
using core::SpeedLinesLayout;
using core::SpeedLinesSettings;
using core::SpeedLinesStyle;
constexpr double kPi = std::numbers::pi;
constexpr double kDegree = kPi / 180.;
constexpr std::uint32_t kStreakIds = 0x40000000u, kBundleIds = 0x20000000u;

enum Channel : std::uint64_t { slot = 1, bundle_slot, edge, angle, length, bundle_length, width, opacity, phase, presence,
                               rough_left, rough_right, delay };

std::uint64_t mix64(std::uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}
double hash01(std::uint64_t seed, std::uint64_t id, std::uint64_t channel, std::uint64_t cycle,
              std::uint64_t epoch) noexcept {
  auto h = mix64(seed ^ mix64(id + 0x632BE59BD9B4E019ull * channel));
  h = mix64(h ^ mix64(cycle * 0x8CB92BA72F3D8DD7ull + epoch));
  return double(h >> 11) * 0x1.0p-53;
}
// Boil blends each line's resting random value toward the value of the current
// hold; Amount 1 redraws completely on every hold.
struct Randoms final {
  std::uint64_t seed{};
  std::uint64_t epoch{};
  double amount{};
  [[nodiscard]] double operator()(std::uint64_t id, Channel channel, std::uint64_t cycle = 0) const noexcept {
    const double base = hash01(seed, id, channel, cycle, 0);
    if (epoch == 0 || amount <= 0.) return base;
    return base + (hash01(seed, id, channel, cycle, epoch) - base) * amount;
  }
  [[nodiscard]] double fixed(std::uint64_t id, Channel channel, std::uint64_t cycle = 0) const noexcept {
    return hash01(seed, id, channel, cycle, 0);
  }
};

// Smooth value noise in -1..1 for both edges of one line (lattice spacing 1);
// boils with Randoms. Samples arrive in order, so lattice values are hashed
// once per cell rather than once per vertex.
class EdgeNoise final {
public:
  EdgeNoise(const Randoms* random, std::uint64_t id) noexcept : random_(random), id_(id) {}
  [[nodiscard]] std::pair<double, double> at(double x) noexcept {
    const double cell = std::floor(x), f = x - cell;
    const auto i = std::int64_t(cell);
    if (i != cell_) {
      cell_ = i;
      const auto lattice = std::uint64_t(i + (std::int64_t(1) << 40));
      left_[0] = (*random_)(id_, rough_left, lattice); left_[1] = (*random_)(id_, rough_left, lattice + 1);
      right_[0] = (*random_)(id_, rough_right, lattice); right_[1] = (*random_)(id_, rough_right, lattice + 1);
    }
    const double w = f * f * (3. - 2. * f);
    return {2. * (left_[0] + (left_[1] - left_[0]) * w) - 1., 2. * (right_[0] + (right_[1] - right_[0]) * w) - 1.};
  }
private:
  const Randoms* random_;
  std::uint64_t id_;
  std::int64_t cell_{std::numeric_limits<std::int64_t>::min()};
  double left_[2]{}, right_[2]{};
};

Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
Point scale(Point a, double s) noexcept { return {a.x * s, a.y * s}; }
Point direction(double radians) noexcept { return {std::cos(radians), std::sin(radians)}; }
double length_of(Point a) noexcept { return std::hypot(a.x, a.y); }

// Rotated superellipse; Roundness 1 is an ellipse, 0 approaches a rectangle.
struct ClearZone final {
  Point center;
  double a{}, b{}, n{2.}, cos_r{1.}, sin_r{};
  bool active{};
  double rotation{};
  [[nodiscard]] double radius(double theta) const noexcept {
    if (!active) return 0.;
    const double phi = theta - rotation;
    const double c = std::abs(std::cos(phi)) / a, s = std::abs(std::sin(phi)) / b;
    if (n == 2.) return 1. / std::sqrt(c * c + s * s); // Ellipse: exact without pow.
    const double m = std::max(c, s);
    if (m <= 0.) return 0.;
    return 1. / (m * std::pow(std::pow(c / m, n) + std::pow(s / m, n), 1. / n));
  }
  [[nodiscard]] bool inside(Point p) const noexcept {
    if (!active) return false;
    const Point d = sub(p, center);
    const double x = std::abs(d.x * cos_r + d.y * sin_r) / a, y = std::abs(-d.x * sin_r + d.y * cos_r) / b;
    if (std::max(x, y) >= 1.) return false;
    return n == 2. ? x * x + y * y < 1. : std::pow(x, n) + std::pow(y, n) < 1.;
  }
  [[nodiscard]] double bound() const noexcept { return active ? std::hypot(a, b) : 0.; }
};

// Polyline measured by arc length with smoothly interpolated vertex tangents.
struct PathMeasure final {
  std::vector<Point> points, tangents;
  std::vector<double> lengths;
  [[nodiscard]] double total() const noexcept { return lengths.empty() ? 0. : lengths.back(); }
  explicit PathMeasure(std::span<const Point> path) {
    for (const auto& p : path)
      if (points.empty() || length_of(sub(p, points.back())) > 1e-9) points.push_back(p);
    if (points.size() < 2) { points.clear(); return; }
    lengths.resize(points.size());
    for (std::size_t i = 1; i < points.size(); ++i) lengths[i] = lengths[i - 1] + length_of(sub(points[i], points[i - 1]));
    tangents.resize(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
      const auto& before = points[i == 0 ? 0 : i - 1];
      const auto& after = points[std::min(i + 1, points.size() - 1)];
      Point t = sub(after, before);
      const double l = length_of(t);
      tangents[i] = l > 0 ? scale(t, 1. / l) : Point{1., 0.};
    }
  }
  void sample(double s, Point& point, Point& tangent) const noexcept {
    s = std::clamp(s, 0., total());
    const auto it = std::upper_bound(lengths.begin(), lengths.end(), s);
    const std::size_t i = std::min<std::size_t>(std::size_t(std::max<std::ptrdiff_t>(it - lengths.begin(), 1)),
                                                points.size() - 1);
    const double span = lengths[i] - lengths[i - 1];
    const double f = span > 0 ? (s - lengths[i - 1]) / span : 0.;
    point = add(points[i - 1], scale(sub(points[i], points[i - 1]), f));
    Point t = add(tangents[i - 1], scale(sub(tangents[i], tangents[i - 1]), f));
    const double l = length_of(t);
    if (l > 0.) {
      tangent = scale(t, 1. / l);
    } else {
      const Point chord = sub(points[i], points[i - 1]);
      const double chord_length = length_of(chord);
      tangent = chord_length > 0. ? scale(chord, 1. / chord_length) : Point{1., 0.};
    }
  }
};

// One raw line before clear-zone trimming: a circular arc (Bend) or a run
// along the guide path offset across its band.
struct Centerline final {
  Point start;
  double heading{}, turn{}, length{};
  const PathMeasure* path{};
  double path_start{}, offset{};
  [[nodiscard]] Point at(double t) const noexcept {
    const double d = t * length;
    if (path) {
      Point p, tangent;
      path->sample(path_start + d, p, tangent);
      return add(p, scale(Point{-tangent.y, tangent.x}, offset));
    }
    if (std::abs(turn) < 1e-9) return add(start, scale(direction(heading), d));
    const double k = turn / length;
    return add(start, Point{(std::sin(heading + k * d) - std::sin(heading)) / k,
                            -(std::cos(heading + k * d) - std::cos(heading)) / k});
  }
  // Unit direction of travel at `t` (Roughness offsets edges along its normal).
  [[nodiscard]] Point tangent(double t) const noexcept {
    if (path) {
      Point p, result;
      path->sample(path_start + t * length, p, result);
      return result;
    }
    return direction(heading + turn * t);
  }
  // The same curve restricted to [a, b], reparameterized over 0..1.
  [[nodiscard]] Centerline sub(double a, double b) const noexcept {
    Centerline result = *this;
    result.length = length * (b - a);
    if (path) {
      result.path_start = path_start + a * length;
    } else {
      result.start = at(a);
      result.heading = heading + turn * a;
      result.turn = turn * (b - a);
    }
    return result;
  }
};

// Parameter span of `line` after `t_begin` that lies on the frame: where it
// first enters and last leaves it, or the whole remainder when it never does.
std::pair<double, double> frame_span(const Centerline& line, double t_begin, const core::Rect& frame) {
  const double x1 = frame.x + frame.width, y1 = frame.y + frame.height;
  if (!line.path && std::abs(line.turn) < 1e-9) {
    // Straight lines clip analytically against the frame's slabs.
    const Point d = scale(direction(line.heading), line.length);
    double lo = t_begin, hi = 1.;
    const auto slab = [&](double origin, double delta, double low, double high) {
      if (std::abs(delta) < 1e-12) return origin >= low && origin <= high;
      const double a = (low - origin) / delta, b = (high - origin) / delta;
      lo = std::max(lo, std::min(a, b));
      hi = std::min(hi, std::max(a, b));
      return true;
    };
    if (!slab(line.start.x, d.x, frame.x, x1) || !slab(line.start.y, d.y, frame.y, y1) || lo > hi) return {t_begin, 1.};
    return {lo, hi};
  }
  const auto inside = [&](double t) {
    const Point p = line.at(t);
    return p.x >= frame.x && p.x <= x1 && p.y >= frame.y && p.y <= y1;
  };
  constexpr int samples = 16;
  const auto sample = [&](int k) { return t_begin + (1. - t_begin) * double(k) / samples; };
  int first = -1, last = -1;
  for (int k = 0; k <= samples; ++k)
    if (inside(sample(k))) { if (first < 0) first = k; last = k; }
  if (first < 0) return {t_begin, 1.};
  const auto refine = [&](double out, double in) {
    for (int i = 0; i < 8; ++i) { const double mid = (out + in) * .5; (inside(mid) ? in : out) = mid; }
    return in;
  };
  return {first > 0 ? refine(sample(first - 1), sample(first)) : t_begin,
          last < samples ? refine(sample(last + 1), sample(last)) : 1.};
}

struct Profile final {
  double start{}, end{}, curve{1.};
  [[nodiscard]] double at(double tau) const noexcept {
    const auto shape = [&](double x) { return curve == 1. ? x : std::pow(x, curve); };
    if (start > 0 && tau < start) return shape(std::max(tau, 0.) / start);
    if (end > 0 && tau > 1. - end) return shape(std::max(1. - tau, 0.) / end);
    return 1.;
  }
};

struct LineValues final {
  double grow{}, edge_jitter{}, angle{}, length{}, width{}, taper_start{}, taper_end{}, bend{}, opacity{}, softness{},
      gradient{}, roughness{}, presence{1.};
};

// Per-run finish: `origin` is the parameter where the line becomes visible
// (Gradient/Fade start there); Roughness scales with `rough_width`, the
// line's own width, so Uni Flash outlines follow their spike's edges.
// `noise_offset` keeps a grown line's Roughness fixed to the full line.
struct Finish final {
  double origin{}, softness{}, gradient{}, roughness{}, rough_width{}, noise_offset{};
};

class Builder final {
public:
  Builder(const SpeedLinesSettings& s, const SpeedLinesLayoutInput& in, SpeedLinesGeometry& out)
      : settings_(s), input_(in), out_(out) {}
  const SpeedLinesSettings& settings_;
  const SpeedLinesLayoutInput& input_;
  SpeedLinesGeometry& out_;
  int taper_steps_{6};
  double turn_step_{6. * kDegree};
  int rough_steps_{512};             // Most Roughness subdivisions per run.
  const Randoms* random_{};

  [[nodiscard]] double field(std::string_view property, Point anchor, std::size_t index, std::size_t count,
                             double base) const {
    const auto* fields = input_.fields;
    if (!fields || !fields->value || !fields->drives(property)) return base;
    const double value = fields->value(property, anchor, index, count, base);
    return std::isfinite(value) ? value : base;
  }
  // Per-line targets resolve their range and Field drive once per layout.
  struct Channel final { std::string_view id; double core::SpeedLinesSettings::*member; double LineValues::*out; double low, high; bool driven; };
  std::array<Channel, 12> channels_{};
  bool presence_driven_{}, clear_driven_{};
  void prepare_channels() {
    using S = core::SpeedLinesSettings;
    const std::array<std::tuple<std::string_view, double S::*, double LineValues::*>, 12> sources{{
        {"speed_lines.grow", &S::grow, &LineValues::grow},
        {"speed_lines.edge_jitter", &S::edge_jitter, &LineValues::edge_jitter},
        {"speed_lines.angle", &S::angle, &LineValues::angle},
        {"speed_lines.length", &S::length, &LineValues::length},
        {"speed_lines.width", &S::width, &LineValues::width},
        {"speed_lines.taper_start", &S::taper_start, &LineValues::taper_start},
        {"speed_lines.taper_end", &S::taper_end, &LineValues::taper_end},
        {"speed_lines.bend", &S::bend, &LineValues::bend},
        {"speed_lines.line_opacity", &S::line_opacity, &LineValues::opacity},
        {"speed_lines.softness", &S::softness, &LineValues::softness},
        {"speed_lines.gradient", &S::gradient, &LineValues::gradient},
        {"speed_lines.roughness", &S::roughness, &LineValues::roughness}}};
    const auto* fields = input_.fields && input_.fields->value ? input_.fields : nullptr;
    for (std::size_t i = 0; i < sources.size(); ++i) {
      const auto& [id, member, out] = sources[i];
      const auto* p = core::find_speed_lines_property(id);
      channels_[i] = {id, member, out, p->minimum, p->maximum, fields && fields->drives(id)};
    }
    presence_driven_ = fields && fields->drives(core::kSpeedLinesPresence);
    clear_driven_ = fields && fields->drives(core::kSpeedLinesClearZone);
  }
  [[nodiscard]] LineValues values(Point anchor, std::size_t index, std::size_t count) const {
    LineValues r;
    for (const auto& c : channels_) {
      double value = settings_.*c.member;
      if (c.driven) {
        const double sampled = input_.fields->value(c.id, anchor, index, count, value);
        value = std::clamp(std::isfinite(sampled) ? sampled : value, c.low, c.high);
      }
      r.*c.out = value;
    }
    r.presence = presence_driven_ ? std::clamp(field(core::kSpeedLinesPresence, anchor, index, count, 1.), 0., 1.) : 1.;
    return r;
  }

  // Visible parameter intervals after the clear zone (analytic start for
  // Radial) and the Clear Zone Field; returns false when nothing remains.
  void visible_runs(const Centerline& line, double t_begin, const ClearZone& zone, bool test_zone,
                    std::size_t index, std::size_t count, double width, std::vector<std::pair<double, double>>& runs) const {
    runs.clear();
    const bool field_zone = clear_driven_;
    if (t_begin >= 1.) return;
    if (!test_zone && !field_zone) { runs.emplace_back(t_begin, 1.); return; }
    const int k = std::clamp(int(line.length * (1. - t_begin) / std::max(width * 2., 4.)), 8, 48);
    const auto blocked = [&](double t) {
      const Point p = line.at(t);
      if (test_zone && zone.inside(p)) return true;
      return field_zone && field(core::kSpeedLinesClearZone, p, index, count, 1.) >= .5;
    };
    const auto refine = [&](double open, double closed) {
      for (int i = 0; i < 6; ++i) {
        const double mid = (open + closed) * .5;
        (blocked(mid) ? closed : open) = mid;
      }
      return open;
    };
    double previous_t = t_begin;
    bool previous = blocked(t_begin);
    double run_start = previous ? -1. : t_begin;
    for (int i = 1; i <= k; ++i) {
      const double t = t_begin + (1. - t_begin) * double(i) / k;
      const bool now = blocked(t);
      if (now != previous) {
        const double edge = now ? refine(previous_t, t) : refine(t, previous_t);
        if (now) runs.emplace_back(run_start, edge);
        else run_start = edge;
      }
      previous = now;
      previous_t = t;
    }
    if (!previous) runs.emplace_back(run_start, 1.);
  }

  // Appends one tapered run; returns false when the vertex budget is exhausted.
  bool emit(const Centerline& line, double t0, double t1, double width, const Profile& profile, std::uint32_t id,
            Point anchor, double opacity, bool paper, const Finish& finish) {
    const double run_length = (t1 - t0) * line.length;
    if (run_length < .25 || width <= 0 || opacity <= 0) return true;
    std::vector<double>& taus = taus_;
    taus.clear();
    taus.push_back(0.);
    taus.push_back(1.);
    const double a = profile.start, b = profile.end;
    // A straight wedge is exact with its end points; curved tapers subdivide.
    const int steps = std::abs(profile.curve - 1.) < 1e-9 ? 1 : taper_steps_;
    for (int j = 1; j <= steps; ++j) {
      const double f = steps == 1 ? 1. : std::pow(double(j) / steps, 1. / profile.curve);
      if (a > 0) taus.push_back(a * f);
      if (b > 0) taus.push_back(1. - b * f);
    }
    if (line.path) {
      const double s0 = line.path_start + t0 * line.length, s1 = line.path_start + t1 * line.length;
      for (double s : line.path->lengths)
        if (s > s0 && s < s1) taus.push_back((s - s0) / (s1 - s0));
    } else if (std::abs(line.turn) > 1e-9) {
      const int turn_count = int(std::ceil(std::abs(line.turn) * (t1 - t0) / turn_step_));
      for (int j = 1; j < turn_count; ++j) taus.push_back(double(j) / turn_count);
    }
    const bool rough = finish.roughness > 0 && finish.rough_width > 0 && random_;
    const bool baked = rough && input_.roughness_geometry;
    if (baked) {
      const int rough_count = std::min(rough_steps_, int(std::ceil(run_length * 3. / settings_.roughness_scale)));
      for (int j = 1; j < rough_count; ++j) taus.push_back(double(j) / rough_count);
    }
    std::sort(taus.begin(), taus.end());
    taus.erase(std::unique(taus.begin(), taus.end(), [](double x, double y) { return y - x < 1e-6; }), taus.end());
    if (out_.vertices.size() + taus.size() > input_.max_vertices) { out_.truncated = true; return false; }
    SpeedLine result;
    result.first = std::uint32_t(out_.vertices.size());
    double min_x = 1e300, min_y = 1e300, max_x = -1e300, max_y = -1e300;
    const double visible = std::max(1. - finish.origin, 1e-9);
    EdgeNoise noise(random_, id);
    // Straight lines skip the per-vertex trigonometry of Centerline.
    const bool straight = !line.path && std::abs(line.turn) < 1e-9;
    const Point heading = straight ? direction(line.heading) : Point{};
    for (double tau : taus) {
      const double t = t0 + (t1 - t0) * tau, taper = profile.at(tau);
      Point p = straight ? add(line.start, scale(heading, t * line.length)) : line.at(t);
      double half = .5 * width * taper;
      // Each edge moves on its own noise; amplitude follows the taper so tips stay sharp.
      const double amp = rough ? finish.roughness * .5 * finish.rough_width * taper : 0.;
      if (baked && amp > 0) {
        const Point d = straight ? heading : line.tangent(t);
        const auto [l, r] = noise.at((finish.noise_offset + t * line.length) / settings_.roughness_scale);
        const double left = half + amp * l, right = half + amp * r;
        p = add(p, scale(Point{-d.y, d.x}, (left - right) * .5));
        half = (left + right) * .5;
      }
      out_.vertices.push_back({p, half, std::clamp((t - finish.origin) / visible, 0., 1.), finish.noise_offset + t * line.length,
                               baked ? 0. : amp});
      min_x = std::min(min_x, p.x); min_y = std::min(min_y, p.y);
      max_x = std::max(max_x, p.x); max_y = std::max(max_y, p.y);
    }
    result.count = std::uint32_t(taus.size());
    if (input_.cull_margin >= 0) {
      const auto& f = input_.frame;
      const double m = input_.cull_margin + width;
      if (max_x < f.x - m || max_y < f.y - m || min_x > f.x + f.width + m || min_y > f.y + f.height + m) {
        out_.vertices.resize(result.first);
        return true;
      }
    }
    result.id = id;
    result.anchor = anchor;
    result.start = out_.vertices[result.first].point;
    result.opacity = std::clamp(opacity, 0., 1.);
    result.softness = std::max(finish.softness, 0.);
    result.gradient = paper ? 0. : std::clamp(finish.gradient, 0., 1.);
    if (rough && !baked) {
      result.noise_seed = 1024. * hash01(random_->seed, id, rough_left, 0, 0);
      result.noise_seed_boil = 1024. * hash01(random_->seed, id, rough_left, 0, random_->epoch);
    }
    result.paper = paper;
    out_.lines.push_back(result);
    return true;
  }

private:
  std::vector<double> taus_;
};

double fract(double x) noexcept { return x - std::floor(x); }
}  // namespace

SpeedLinesGeometry layout_speed_lines(const SpeedLinesSettings& s, const SpeedLinesLayoutInput& input) {
  SpeedLinesGeometry out;
  if (!core::valid_speed_lines(s) || input.frame.empty()) return out;
  const Point origin = input.origin.value_or(Point{input.frame.x + input.frame.width * .5, input.frame.y + input.frame.height * .5});
  const Point center{origin.x + s.center_x, origin.y + s.center_y};
  ClearZone zone;
  zone.center = center;
  zone.a = s.clear_width * .5;
  zone.b = s.clear_height * .5;
  zone.n = s.clear_roundness >= 1. ? 2. : 2. / (.02 + .98 * std::clamp(s.clear_roundness, 0., 1.));
  zone.cos_r = std::cos(s.clear_rotation * kDegree);
  zone.sin_r = std::sin(s.clear_rotation * kDegree);
  zone.rotation = s.clear_rotation * kDegree;
  zone.active = zone.a > 0 && zone.b > 0;
  const bool radial = s.layout == SpeedLinesLayout::radial;
  const auto style = radial ? s.style : SpeedLinesStyle::lines;
  const PathMeasure measure(s.layout == SpeedLinesLayout::path ? input.path : std::span<const Point>{});
  if (s.layout == SpeedLinesLayout::path && measure.total() <= 0) return out;

  Randoms random{std::uint64_t(s.seed) * 0x9E3779B97F4A7C15ull + 17, 0, s.boil_amount};
  if (s.boil_hold > 0) {
    const auto f = input.frame_index;
    const auto hold = std::int64_t(s.boil_hold);
    random.epoch = std::uint64_t((f >= 0 ? f / hold : -((-f + hold - 1) / hold)) + (std::int64_t(1) << 40));
  }
  Builder builder(s, input, out);
  builder.prepare_channels();
  builder.random_ = &random;
  const std::size_t n = std::size_t(s.count);
  // Coarsen subdivision when the estimate exceeds the vertex budget.
  const double estimate = double(n) * (4. + 2. * builder.taper_steps_ + std::abs(s.bend) / 6.);
  if (estimate > double(input.max_vertices)) {
    builder.taper_steps_ = 2;
    builder.turn_step_ = 20. * kDegree;
  }
  // Roughness subdivision shares what the budget leaves per line.
  builder.rough_steps_ = int(std::clamp(double(input.max_vertices) / double(std::max<std::size_t>(n, 1)) * .5, 4., 512.));

  // Frame extents relative to Center.
  const Point corners[4]{{input.frame.x, input.frame.y}, {input.frame.x + input.frame.width, input.frame.y},
                         {input.frame.x, input.frame.y + input.frame.height},
                         {input.frame.x + input.frame.width, input.frame.y + input.frame.height}};
  double reach = 0;
  for (const auto& c : corners) reach = std::max(reach, length_of(sub(c, center)));
  const double base_angle = s.angle * kDegree;
  const Point along = direction(base_angle), across{-along.y, along.x};
  double along_min = 1e300, along_max = -1e300, across_min = 1e300, across_max = -1e300;
  for (const auto& c : corners) {
    const Point d = sub(c, center);
    const double u = d.x * along.x + d.y * along.y, v = d.x * across.x + d.y * across.y;
    along_min = std::min(along_min, u); along_max = std::max(along_max, u);
    across_min = std::min(across_min, v); across_max = std::max(across_max, v);
  }
  const double margin = s.width;
  across_min -= margin; across_max += margin;

  const auto jitter_scale = [&](double radius, double length) { return radius > 0 ? radius : length * .25; };
  const auto slot_anchor = [&](double u) -> Point {
    switch (s.layout) {
      case SpeedLinesLayout::radial: {
        const double theta = 2. * kPi * u + base_angle;
        return add(center, scale(direction(theta), std::max(zone.radius(theta), s.length * .25 * double(!zone.active))));
      }
      case SpeedLinesLayout::parallel: return add(center, scale(across, across_min + u * (across_max - across_min)));
      case SpeedLinesLayout::path: {
        Point p, t;
        measure.sample(measure.total() * .5, p, t);
        return add(p, scale(Point{-t.y, t.x}, (u - .5) * s.band_width));
      }
    }
    return center;
  };

  // Density reshapes slot positions through the inverse of its cumulative weight.
  std::vector<double> cdf;
  if (input.fields && input.fields->drives(core::kSpeedLinesDensity)) {
    constexpr std::size_t bins = 512;
    cdf.assign(bins + 1, 0.);
    for (std::size_t k = 0; k < bins; ++k) {
      const double u = (double(k) + .5) / bins;
      const double w = builder.field(core::kSpeedLinesDensity, slot_anchor(u), k, bins, 1.);
      cdf[k + 1] = cdf[k] + std::max(0., std::isfinite(w) ? w : 0.);
    }
    if (cdf.back() <= 0) return out;
    for (auto& c : cdf) c /= cdf.back();
  }
  const auto warp = [&](double u) {
    if (cdf.empty()) return u;
    const auto it = std::upper_bound(cdf.begin(), cdf.end(), u);
    const std::size_t k = std::clamp<std::size_t>(std::size_t(it - cdf.begin()), 1, cdf.size() - 1);
    const double span = cdf[k] - cdf[k - 1];
    const double f = span > 0 ? (u - cdf[k - 1]) / span : 0.;
    return (double(k - 1) + f) / double(cdf.size() - 1);
  };

  std::vector<std::pair<double, double>> runs;
  const std::size_t bundle = std::size_t(std::max(1, s.bundle_size));
  struct Pending final {
    Centerline line; double t_begin; double width; Profile profile; std::uint32_t id; Point anchor; double opacity; bool test_zone;
    Finish finish;
  };
  std::vector<Pending> pending;
  pending.reserve(n);
  // Stagger gives each line a stable delay and its own share of Grow's range.
  const double stagger = std::clamp(s.grow_stagger, 0., 1.);
  // Flash styles pull each direction in with its Field-shortened Length, so
  // spike starts, Paper and fill shrink together instead of stranding the roots.
  const auto flash_scale = [&](const LineValues& v) {
    return style != SpeedLinesStyle::lines && s.length > 0 ? std::clamp(v.length / s.length, 0., 1.) : 1.;
  };
  const auto grown = [&](double value, std::size_t i) {
    const double g = std::clamp(value, 0., 1.);
    if (stagger <= 0) return g;
    return std::clamp((g - stagger * random.fixed(i, delay)) / std::max(1. - stagger, 1e-6), 0., 1.);
  };
  // Grow shrinks a line toward its pivot on the frame; every visible run
  // re-tapers, so the leading tip stays sharp while it grows. Returns the
  // Roughness offset that keeps the noise fixed to the full line.
  const auto grow_line = [&](Centerline& line, double& t_begin, double g) {
    if (g >= 1.) return 0.;
    const auto [lo, hi] = frame_span(line, t_begin, input.frame);
    const double pivot = s.grow_from == SpeedLinesGrowFrom::start ? lo
        : s.grow_from == SpeedLinesGrowFrom::end ? hi : (lo + hi) * .5;
    const double a = pivot - g * (pivot - t_begin), b = pivot + g * (1. - pivot);
    const double offset = a * line.length;
    line = line.sub(a, b);
    t_begin = 0.;
    return offset;
  };
  // Beta Flash draws its spikes in Paper over the Color fill. Each spike runs
  // in from the center, so the white middle is built from the spikes alone and
  // fills in as they arrive instead of showing a separate shape.
  const bool beta = style == SpeedLinesStyle::beta_flash;
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t b = i / bundle, first = b * bundle, members = std::min(bundle, n - first);
    const double base = (double(i) + .5) / double(n);
    const double bundle_center = (double(first) + double(members) * .5) / double(n);
    double u = base + (bundle_center - base) * s.bundling * .85;
    u += (random(kBundleIds + b, bundle_slot) - .5) * s.spacing_random * double(members) / double(n) * .6;
    u += (random(i, slot) - .5) * s.spacing_random / double(n) * (1. - .6 * s.bundling);
    u = radial ? fract(u) : std::clamp(u, 0., std::nextafter(1., 0.));
    u = warp(u);
    // Travel phase never boils, so lines keep moving smoothly; every wrap
    // (cycle) draws new random values for the line.
    std::uint64_t cycle = 0;
    double travel_fraction = 0.;
    if (s.travel != 0) {
      const double reference = std::max(radial ? reach + s.length : (s.layout == SpeedLinesLayout::parallel
          ? along_max - along_min : measure.total()) + s.length, 1.);
      const double position = random.fixed(i, phase) + s.travel * input.seconds / reference;
      const double whole = std::floor(position);
      cycle = std::uint64_t(std::int64_t(whole) + (std::int64_t(1) << 40));
      travel_fraction = position - whole;
    }
    const double length_mix = random(i, length, cycle) +
        (random(kBundleIds + b, bundle_length, cycle) - random(i, length, cycle)) * s.bundling;
    Point anchor;
    Centerline line;
    double t_begin = 0.;
    bool test_zone = false;
    LineValues v;
    double len = 0., g = 0.;
    std::optional<Profile> profile;
    if (radial) {
      anchor = slot_anchor(u);
      v = builder.values(anchor, i, n);
      g = grown(v.grow, i);
      if (random.fixed(i, presence) >= v.presence || g <= 0) continue;
      const double theta = 2. * kPi * u + (v.angle - s.angle) * kDegree + base_angle +
          (random(i, angle, cycle) - .5) * 2. * s.angle_jitter * kDegree;
      const double rb = zone.radius(theta);
      const double r0 = flash_scale(v) * (rb + v.edge_jitter * jitter_scale(rb, v.length) * random(i, edge, cycle));
      len = v.length * (1. - s.length_random * length_mix);
      if (len <= 0) continue;
      // Travelling lines slide from inside the zone (hidden) to beyond the frame.
      const double s0 = s.travel != 0 ? r0 - len + travel_fraction * std::max(reach + len - r0, 1.) : r0;
      t_begin = s0 < r0 ? (r0 - s0) / len : 0.;
      line = Centerline{add(center, scale(direction(theta), s0)), theta, v.bend * kDegree, len};
      if (beta && s.travel == 0) {
        const double total = r0 + len;
        line = Centerline{center, theta, v.bend * kDegree, total};
        // Taper Start points the needle's center end; at 0 spikes keep full width
        // inside the zone, so neighbours overlap into a solid white middle.
        // While growing, the leading end stays pointed and widens as it arrives.
        const double pointed = (r0 + v.taper_start * len) / total;
        profile = Profile{pointed + g * (v.taper_start - pointed), v.taper_end * len / total, s.taper_curve};
      }
    } else {
      // Parallel and Path: lines start at a random (or travelling) position along the axis.
      const double range = (s.layout == SpeedLinesLayout::parallel ? along_max - along_min : measure.total()) + s.length;
      const double fraction = s.travel != 0 ? travel_fraction : random(i, phase);
      double start_along = 0.;
      if (s.layout == SpeedLinesLayout::parallel) {
        start_along = along_min - s.length + fraction * range;
        anchor = add(center, add(scale(across, across_min + u * (across_max - across_min)), scale(along, start_along)));
      } else {
        start_along = -s.length + fraction * range;
        Point p, t;
        measure.sample(start_along, p, t);
        anchor = add(p, scale(Point{-t.y, t.x}, (u - .5) * s.band_width));
      }
      v = builder.values(anchor, i, n);
      g = grown(v.grow, i);
      if (random.fixed(i, presence) >= v.presence || g <= 0) continue;
      len = v.length * (1. - s.length_random * length_mix);
      if (len <= 0) continue;
      if (s.layout == SpeedLinesLayout::parallel) {
        const double heading = v.angle * kDegree + (random(i, angle, cycle) - .5) * 2. * s.angle_jitter * kDegree;
        line = Centerline{anchor, heading, v.bend * kDegree, len};
      } else {
        line = Centerline{{}, 0., 0., len, &measure, start_along, (u - .5) * s.band_width};
      }
      // Skip the exact test when the line cannot reach the zone's bounding circle.
      test_zone = zone.active && (line.path || length_of(sub(anchor, center)) <
          zone.bound() + len * (1. + std::abs(v.bend) * kDegree));
    }
    const double noise_offset = grow_line(line, t_begin, g);
    const double w = v.width * (1. - s.width_random * random(i, width, cycle));
    pending.push_back({line, t_begin, w, profile.value_or(Profile{v.taper_start, v.taper_end, s.taper_curve}), std::uint32_t(i), anchor,
                       v.opacity * (1. - s.opacity_random * random(i, opacity, cycle)), test_zone,
                       Finish{t_begin, v.softness, style == SpeedLinesStyle::lines ? v.gradient : 0., v.roughness, w,
                              noise_offset}});
  }

  // Uni Flash outlines go first so neighbouring spikes stay solid.
  const double outline = style == SpeedLinesStyle::uni_flash ? s.outline_width : 0.;
  bool budget = true;
  if (outline > 0) {
    for (const auto& p : pending) {
      builder.visible_runs(p.line, p.t_begin, zone, p.test_zone, p.id, n, p.width, runs);
      for (const auto& [t0, t1] : runs) {
        // Grow the run past both tips (Centerline::at extrapolates) so outlines stay pointed.
        const double extend = outline * 2. / std::max(p.line.length, 1e-9);
        if (!(budget = builder.emit(p.line, t0 - extend, t1 + extend, p.width + 2. * outline, p.profile, p.id,
                                    p.anchor, p.opacity, true, p.finish))) break;
      }
      if (!budget) break;
    }
  }
  for (const auto& p : pending) {
    if (!budget) break;
    builder.visible_runs(p.line, p.t_begin, zone, p.test_zone, p.id, n, p.width, runs);
    for (const auto& [t0, t1] : runs)
      if (!(budget = builder.emit(p.line, t0, t1, p.width, p.profile, p.id, p.anchor, p.opacity, beta, p.finish))) break;
  }

  // Grow fades the fills in; they never change shape, so no edge sweeps across
  // the frame while lines grow (Grow From does not apply to fills).
  const double grow = std::clamp(s.grow, 0., 1.);
  out.paper_opacity = out.fill_opacity = grow;
  if (style == SpeedLinesStyle::lines) { out.fade_start = s.fade_start; out.fade_end = s.fade_end; }
  out.noise_boil = random.epoch != 0 ? std::clamp(s.boil_amount, 0., 1.) : 0.;
  if (style == SpeedLinesStyle::lines || grow <= 0) return out;
  // Fills and Streaks sample the line Fields at the slot anchor of each
  // direction: a Field on Presence or Grow pulls the Uni Flash Paper in, and a
  // shorter Length pulls Paper and the Beta Flash fill's inner edge in with the spikes.
  const auto sample = [&](double theta) {
    const double u = fract((theta - base_angle) / (2. * kPi));
    return builder.values(slot_anchor(u), std::min(std::size_t(u * double(n)), n - 1), n);
  };
  const auto cover = [](const LineValues& v) { return v.presence * std::clamp(v.grow, 0., 1.); };
  constexpr int samples = 256;
  std::array<double, samples> covers{}, scales{};
  for (int k = 0; k < samples; ++k) {
    const auto v = sample(2. * kPi * k / samples);
    covers[k] = cover(v); scales[k] = flash_scale(v);
  }
  if (zone.active && !beta) {
    out.paper_fill.reserve(samples);
    for (int k = 0; k < samples; ++k) {
      const double theta = 2. * kPi * k / samples;
      const double rb = zone.radius(theta);
      // Paper reaches the mean spike start so jittered spikes never float;
      // the overall Grow fades it, a Field shrinks it per direction.
      const double shrink = std::min(covers[k] / grow, 1.) * scales[k];
      out.paper_fill.push_back(add(center, scale(direction(theta), shrink * (rb + s.edge_jitter * rb * .5))));
    }
  }
  if (!beta) return out;
  // The Color fill starts at Fill Start, a fraction of the way from the
  // center to the spike tips (0 fills the whole frame behind the spikes).
  const auto fill_radius = [&](double theta, double pulled) {
    return pulled * s.fill_start * (zone.radius(theta) + s.length);
  };
  out.outside_fill.reserve(samples);
  for (int k = 0; k < samples; ++k) {
    const double theta = 2. * kPi * k / samples;
    out.outside_fill.push_back(add(center, scale(direction(theta), fill_radius(theta, scales[k]))));
  }
  // Paper streaks cut into the fill from near its inner edge to past the frame
  // and grow like the spikes.
  const std::size_t streaks = std::size_t(std::lround(double(n) * s.streaks));
  const Profile streak_profile{1., .25, s.taper_curve};
  for (std::size_t j = 0; j < streaks && budget; ++j) {
    const std::uint64_t id = kStreakIds + j;
    const double theta = 2. * kPi * (double(j) + random(id, slot)) / double(streaks) + base_angle;
    const auto v = sample(theta);
    const double g = grown(v.grow, id);
    if (random.fixed(id, presence) >= v.presence || g <= 0) continue;
    const double pulled = flash_scale(v);
    const double r0 = fill_radius(theta, pulled) + v.length * (.5 + .5 * random(id, edge));
    const double len = pulled * std::max(reach - r0, 0.) * (1.1 - .6 * random(id, length));
    if (len <= 0) continue;
    const double w = v.width * .3 * (1. - s.width_random * random(id, width));
    Centerline line{add(center, scale(direction(theta), r0)), theta, v.bend * kDegree, len};
    double t_begin = 0.;
    const double noise_offset = grow_line(line, t_begin, g);
    budget = builder.emit(line, 0., 1., w, streak_profile, std::uint32_t(id), line.start,
                          v.opacity, true, Finish{0., v.softness, 0., v.roughness, w, noise_offset});
  }
  return out;
}

std::vector<Point> speed_line_outline(const SpeedLinesGeometry& layout, const SpeedLine& line) {
  std::vector<Point> result;
  if (line.count < 2) return result;
  const auto* v = layout.vertices.data() + line.first;
  const std::size_t count = line.count;
  std::vector<Point> normals(count);
  for (std::size_t i = 0; i < count; ++i) {
    const Point t = sub(v[std::min(i + 1, count - 1)].point, v[i == 0 ? 0 : i - 1].point);
    const double l = length_of(t);
    normals[i] = l > 0 ? Point{-t.y / l, t.x / l} : Point{0., 0.};
  }
  result.reserve(count * 2);
  for (std::size_t i = 0; i < count; ++i) result.push_back(add(v[i].point, scale(normals[i], v[i].half_width)));
  for (std::size_t i = count; i-- > 0;)
    if (v[i].half_width > 1e-9) result.push_back(sub(v[i].point, scale(normals[i], v[i].half_width)));
  return result;
}

std::vector<Point> clip_polygon_to_rect(std::span<const Point> polygon, core::Rect rect) {
  std::vector<Point> current(polygon.begin(), polygon.end()), next;
  const auto clip = [&](auto inside, auto intersect) {
    next.clear();
    for (std::size_t i = 0; i < current.size(); ++i) {
      const Point a = current[i], b = current[(i + 1) % current.size()];
      const bool ia = inside(a), ib = inside(b);
      if (ia && ib) next.push_back(b);
      else if (ia) next.push_back(intersect(a, b));
      else if (ib) { next.push_back(intersect(a, b)); next.push_back(b); }
    }
    current.swap(next);
  };
  const auto at_x = [](double x) {
    return [x](Point a, Point b) { const double t = (x - a.x) / (b.x - a.x); return Point{x, a.y + (b.y - a.y) * t}; };
  };
  const auto at_y = [](double y) {
    return [y](Point a, Point b) { const double t = (y - a.y) / (b.y - a.y); return Point{a.x + (b.x - a.x) * t, y}; };
  };
  const double x0 = rect.x, y0 = rect.y, x1 = rect.x + rect.width, y1 = rect.y + rect.height;
  if (!current.empty()) clip([x0](Point p) { return p.x >= x0; }, at_x(x0));
  if (!current.empty()) clip([x1](Point p) { return p.x <= x1; }, at_x(x1));
  if (!current.empty()) clip([y0](Point p) { return p.y >= y0; }, at_y(y0));
  if (!current.empty()) clip([y1](Point p) { return p.y <= y1; }, at_y(y1));
  return current;
}

}  // namespace vecto::geometry
