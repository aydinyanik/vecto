#include "thickness_medial.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace vecto::core::thickness {
namespace {
// A constraint takes over once it is kRho*h below the current one; ties within
// kTie*h are broken by slope. kTie < kRho keeps every later takeover a root
// after t; the switch itself happens at the exact crossing just before it.
constexpr double kRho = 1e-9, kTie = 2.5e-10;
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
constexpr int kMaxSteps = 1024;
constexpr double kPi = 3.14159265358979323846;

Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Point operator*(double s, Point a) { return {s * a.x, s * a.y}; }
double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
double length(Point a) { return std::hypot(a.x, a.y); }
Point perp(Point d) { return {-d.y, d.x}; }
Point unit(Point d) { const double l = length(d); return l > 0 ? (1 / l) * d : Point{}; }
Point clockwise(Point e1) { return {e1.y, -e1.x}; }

struct Quadratic final { double x{}, y{}, z{}; };
double poly(Quadratic q, double t) { return (q.z * t + q.y) * t + q.x; }
Quadratic operator+(Quadratic a, Quadratic b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Quadratic operator-(Quadratic a, Quadratic b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Quadratic operator*(double s, Quadratic a) { return {s * a.x, s * a.y, s * a.z}; }

// Real roots of q.x + q.y t + q.z t^2 (numerically stable form).
int roots(Quadratic q, double r[2]) {
  if (q.z == 0) {
    if (q.y == 0) return 0;
    r[0] = -q.x / q.y;
    return 1;
  }
  const double disc = q.y * q.y - 4 * q.z * q.x;
  if (disc < 0) return 0;
  const double s = std::sqrt(disc), v = -0.5 * (q.y + (q.y >= 0 ? s : -s));
  if (v == 0) { r[0] = -q.y / (2 * q.z); return 1; }
  r[0] = v / q.z; r[1] = q.x / v;
  return 2;
}

Point fan_direction(Point e1, double tau) {
  return (1 / (1 + tau * tau)) * ((1 - tau * tau) * e1 + (2 * tau) * clockwise(e1));
}
double half_angle(Point e1, Point d) {
  d = unit(d);
  return dot(d, clockwise(e1)) / (1 + dot(d, e1));
}
bool reflex(const std::vector<Edge>& edges, std::uint32_t i) {
  const auto& e = edges[i];
  return cross(e.a - edges[e.previous].a, e.b - e.a) < 0;
}
void clip_linear(double c0, double c1, double& lo, double& hi) {   // keep c0 + c1 t >= 0
  if (c1 == 0) { if (c0 < 0) hi = lo - 1; return; }
  const double t = -c0 / c1;
  if (c1 > 0) lo = std::max(lo, t); else hi = std::min(hi, t);
}
// Hull of the sub-intervals of [a, b] where f >= 0 and g >= 0.
std::pair<double, double> quadratic_domain(Quadratic f, Quadratic g, double a, double b) {
  double cuts[6]; int n = 0; cuts[n++] = a;
  double r[2];
  for (const auto q : {f, g}) {
    const int m = roots(q, r);
    for (int i = 0; i < m; ++i) if (r[i] > a && r[i] < b) cuts[n++] = r[i];
  }
  cuts[n++] = b;
  for (int i = 1; i < n; ++i)
    for (int j = i; j > 0 && cuts[j] < cuts[j - 1]; --j) std::swap(cuts[j], cuts[j - 1]);
  double lo = b, hi = a;
  for (int i = 0; i + 1 < n; ++i) {
    const double mid = 0.5 * (cuts[i] + cuts[i + 1]);
    if (cuts[i + 1] > cuts[i] && poly(f, mid) >= 0 && poly(g, mid) >= 0) { lo = std::min(lo, cuts[i]); hi = std::max(hi, cuts[i + 1]); }
  }
  return {lo, hi};
}

// Candidate constraint on one site: h = q (polynomial, edge sites) or
// K(1+t^2)/q(t) (fan sites), valid on [lo, hi].
struct Candidate final { Quadratic q; double K{}, lo{}, hi{}; std::uint32_t k{kNone}; };
struct Value final { double h{}, dh{}, ddh{}; std::uint32_t k{kNone}; };

class Sweep final {
 public:
  Sweep(const std::vector<Edge>& edges, double limit) : edges_(edges), n_(std::uint32_t(edges.size())), limit_(limit) {}
  void run(std::uint32_t group, std::vector<Record>& out);

 private:
  bool candidate(std::uint32_t k, Candidate& c) const;
  bool edge_candidate(std::uint32_t k, Candidate& c) const;
  bool fan_candidate(std::uint32_t k, Candidate& c) const;
  Value value(const Candidate& c, double t) const;
  double minimum(const Candidate& c) const;
  void emit(const Candidate& c, double lo, double hi, std::vector<Record>& out) const;
  static bool better(const Value& a, const Value& b);

  const std::vector<Edge>& edges_;
  std::uint32_t n_;
  double limit_;
  bool fan_{};
  std::uint32_t site_{};
  Point sa_, st_, sn_; double length_{};       // edge site frame
  Point sv_, e1_, e2_; double span_{};         // vertex site fan, tau in [0, span]
};

bool Sweep::better(const Value& a, const Value& b) {
  if (a.k == kNone) return false;
  if (b.k == kNone) return true;
  const double tol = kTie * std::max(a.h, b.h) + 1e-300;
  if (a.h < b.h - tol) return true;
  if (a.h > b.h + tol) return false;
  const double dtol = 1e-9 * (std::abs(a.dh) + std::abs(b.dh)) + 1e-300;
  if (a.dh < b.dh - dtol) return true;
  if (a.dh > b.dh + dtol) return false;
  if (a.ddh != b.ddh) return a.ddh < b.ddh;
  return a.k < b.k;
}

bool Sweep::edge_candidate(std::uint32_t k, Candidate& c) const {
  c = {}; c.k = k; c.lo = 0; c.hi = length_;
  if (k < n_) {   // vertex k: disks tangent at u through it
    if (k == site_ || k == edges_[site_].next) return false;
    const Point d = edges_[k].a - sa_;
    const double x = dot(d, st_), y = dot(d, sn_);
    if (!(y > 0) || y > 2 * limit_) return false;
    const double inv = 0.5 / y;
    c.q = {(x * x + y * y) * inv, -x / y, inv};
    return true;
  }
  if (k < 2 * n_) {   // edge line, tangency inside the segment
    const std::uint32_t j = k - n_;
    if (j == site_) return false;
    const Point A = edges_[j].a, w = unit(edges_[j].b - A), m = perp(w);
    const double lg = length(edges_[j].b - A);
    const Point dm = m - sn_;
    const double den = 0.5 * dot(dm, dm);   // 1 - m.n without cancellation
    if (den < 1e-12) return false;
    const double alpha = dot(m, sa_ - A) / den, beta = dot(m, st_) / den, wn = dot(w, sn_);
    const double phi0 = dot(w, sa_ - A) + alpha * wn, phi1 = dot(w, st_) + beta * wn;
    // Radii a hair below zero and feet a hair past the endpoints stay valid: there
    // the line constraint is <= the endpoint's, so rounding at shared corners
    // cannot open a gap that a far constraint would fill.
    clip_linear(alpha + 1e-9 * (std::abs(alpha) + std::abs(beta) * length_) + 1e-15, beta, c.lo, c.hi);
    const double slack = 1e-9 * lg + 1e-15;
    clip_linear(phi0 + slack, phi1, c.lo, c.hi);
    clip_linear(lg + slack - phi0, -phi1, c.lo, c.hi);
    if (!(c.lo < c.hi)) return false;
    if (std::min(alpha + beta * c.lo, alpha + beta * c.hi) > limit_) return false;
    c.q = {alpha, beta, 0};
    return true;
  }
  c.q = {limit_, 0, 0};
  return true;
}

bool Sweep::fan_candidate(std::uint32_t k, Candidate& c) const {
  c = {}; c.k = k; c.lo = 0; c.hi = span_;
  if (k < n_) {   // vertex: disks through both vertices
    if (k == site_) return false;
    const Point d = edges_[k].a - sv_;
    const double dd = dot(d, d);
    if (dd == 0 || dd > 4 * limit_ * limit_) return false;
    const double a1 = dot(e1_, d), b1 = dot(e2_, d);
    c.K = 0.5 * dd; c.q = {a1, 2 * b1, -a1};
    std::tie(c.lo, c.hi) = quadratic_domain(c.q, c.q, 0, span_);
    return c.lo < c.hi;
  }
  if (k < 2 * n_) {   // edge line: disks through the vertex tangent to it
    const std::uint32_t j = k - n_;
    if (j == site_ || j == edges_[site_].previous) return false;
    const Point A = edges_[j].a, w = unit(edges_[j].b - A), m = perp(w);
    const double lg = length(edges_[j].b - A);
    c.K = dot(m, sv_ - A);
    if (!(c.K > 1e-300) || c.K > 2 * limit_) return false;
    const Point dm = m - e1_;
    const double q0 = 0.5 * dot(dm, dm);   // 1 - m.e1 without cancellation
    c.q = {q0, -2 * dot(m, e2_), 2 - q0};
    const Quadratic W{dot(w, e1_), 2 * dot(w, e2_), -dot(w, e1_)};
    const double P = dot(w, sv_ - A), slack = 1e-9 * lg + 1e-15;
    std::tie(c.lo, c.hi) = quadratic_domain((P + slack) * c.q + c.K * W, (lg + slack - P) * c.q - c.K * W, 0, span_);
    return c.lo < c.hi;
  }
  c.K = limit_; c.q = {1, 0, 1};
  return true;
}

bool Sweep::candidate(std::uint32_t k, Candidate& c) const { return fan_ ? fan_candidate(k, c) : edge_candidate(k, c); }

Value Sweep::value(const Candidate& c, double t) const {
  Value v; v.k = c.k;
  if (!fan_) { v.h = poly(c.q, t); v.dh = 2 * c.q.z * t + c.q.y; v.ddh = 2 * c.q.z; return v; }
  const double Q = poly(c.q, t), dQ = 2 * c.q.z * t + c.q.y;
  if (!(Q > 0)) { v.k = kNone; v.h = std::numeric_limits<double>::infinity(); return v; }
  v.h = c.K * (1 + t * t) / Q;
  v.dh = c.K * (2 * t * Q - (1 + t * t) * dQ) / (Q * Q);
  return v;
}

// Smallest value of a candidate over its own interval (all are unimodal).
double Sweep::minimum(const Candidate& c) const {
  double best = std::min(value(c, c.lo).h, value(c, c.hi).h);
  if (!fan_) {
    if (c.q.z > 0) { const double u = -c.q.y / (2 * c.q.z); if (u > c.lo && u < c.hi) best = std::min(best, poly(c.q, u)); }
    return best;
  }
  double r[2];
  const int m = roots({-c.q.y, 2 * (c.q.x - c.q.z), c.q.y}, r);
  for (int i = 0; i < m; ++i) if (r[i] > c.lo && r[i] < c.hi) best = std::min(best, value(c, r[i]).h);
  return best;
}

void Sweep::emit(const Candidate& c, double lo, double hi, std::vector<Record>& out) const {
  if (!(hi > lo)) return;
  const std::uint32_t k = c.k;
  if (!fan_) {
    if (k >= n_ && k < 2 * n_ && k - n_ < site_) return;   // edge-edge branch emitted by the lower edge
    const Point c0 = sa_ + lo * st_ + poly(c.q, lo) * sn_, c1 = sa_ + hi * st_ + poly(c.q, hi) * sn_;
    Record r;
    if (k >= n_) {   // edge or limit: straight centre path, unit speed
      const double sigma = std::sqrt(1 + c.q.y * c.q.y);
      r.kind = RecordKind::line; r.origin = c0; r.axis = (1 / sigma) * (st_ + c.q.y * sn_);
      r.c[0] = poly(c.q, lo); r.c[1] = c.q.y / sigma; r.lo = 0; r.hi = (hi - lo) * sigma;
      out.push_back(r);
      return;
    }
    // Edge-vertex: re-express as the vertex's fan with this edge as constraint. The
    // disk through q has |c-q| = h and n.(c-q) = h - y, so 1 - n.e1 = y/h exactly.
    const Point q = edges_[k].a;
    const double mid = 0.5 * (lo + hi);
    const Point e1 = unit(sa_ + mid * st_ + poly(c.q, mid) * sn_ - q), e2 = clockwise(e1);
    const double y = dot(sn_, q - sa_), rho = y / poly(c.q, mid);
    const double ne2 = (dot(sn_, e2) < 0 ? -1.0 : 1.0) * std::sqrt(std::max(rho * (2 - rho), 0.0));
    const double t0 = half_angle(e1, c0 - q), t1 = half_angle(e1, c1 - q);
    r.kind = RecordKind::fan; r.origin = q; r.axis = e1;
    r.c[0] = y; r.c[1] = rho; r.c[2] = -2 * ne2; r.c[3] = 2 - rho;
    r.lo = std::min(t0, t1); r.hi = std::max(t0, t1);
    out.push_back(r);
    return;
  }
  if (k >= n_ && k < 2 * n_) return;                        // vertex-edge branch emitted by the edge
  if (k < n_ && reflex(edges_, k) && k < site_) return;     // vertex-vertex branch emitted once
  Record r;
  r.kind = RecordKind::fan; r.origin = sv_; r.axis = e1_;
  r.c[0] = c.K; r.c[1] = c.q.x; r.c[2] = c.q.y; r.c[3] = c.q.z; r.lo = lo; r.hi = hi;
  out.push_back(r);
}

void Sweep::run(std::uint32_t group, std::vector<Record>& out) {
  fan_ = group >= n_;
  site_ = fan_ ? group - n_ : group;
  double end{};
  if (!fan_) {
    sa_ = edges_[site_].a; length_ = length(edges_[site_].b - sa_);
    if (!(length_ > 0)) return;
    st_ = unit(edges_[site_].b - sa_); sn_ = perp(st_); end = length_;
  } else {
    if (!reflex(edges_, site_)) return;
    const auto& e = edges_[site_];
    sv_ = e.a; e1_ = perp(unit(sv_ - edges_[e.previous].a)); e2_ = clockwise(e1_);
    const Point ni = perp(unit(e.b - sv_));
    span_ = dot(e2_, ni) / (1 + dot(e1_, ni)); end = span_;
    if (!(span_ > 0) || !std::isfinite(span_)) return;
  }
  // Every candidate, and an upper bound of the envelope from those valid on the
  // whole site (all are unimodal, so their maximum sits at an end).
  std::vector<Candidate> all;
  all.reserve(2 * std::size_t(n_) + 1);
  double bound = limit_;
  for (std::uint32_t k = 0; k <= 2 * n_; ++k) {
    Candidate c;
    if (!candidate(k, c)) continue;
    if (c.lo <= 0 && c.hi >= end) bound = std::min(bound, std::max(value(c, 0).h, value(c, end).h));
    all.push_back(c);
  }
  std::vector<Candidate> live;
  for (const auto& c : all) if (minimum(c) <= bound * (1 + 1e-9) + 1e-300) live.push_back(c);

  double t = 0, start = 0;
  std::size_t current = live.size();
  int steps = 0;
  for (; steps < kMaxSteps; ++steps) {
    Value best;
    std::size_t chosen = live.size();
    for (std::size_t i = 0; i < live.size(); ++i) {
      const auto& c = live[i];
      if (!(c.lo <= t && t < c.hi)) continue;
      const Value v = value(c, t);
      if (better(v, best)) { best = v; chosen = i; }
    }
    if (chosen == live.size()) break;
    if (chosen != current) {
      if (current != live.size()) emit(live[current], start, t, out);
      current = chosen; start = t;
    }
    const Candidate& c = live[current];
    double next = std::min(end, c.hi), at = next;
    for (std::size_t i = 0; i < live.size(); ++i) {
      if (i == current) continue;
      const auto& o = live[i];
      if (o.hi <= t) continue;
      if (o.lo > t && o.lo < next && value(o, o.lo).h <= (1 - kRho) * value(c, o.lo).h) { next = o.lo; at = o.lo; }
      const Quadratic takeover = fan_ ? o.K * c.q - (1 - kRho) * c.K * o.q : o.q - (1 - kRho) * c.q;
      double r[2];
      const int n = roots(takeover, r);
      for (int j = 0; j < n; ++j) {
        if (!(r[j] > t && r[j] < next && r[j] >= o.lo && r[j] <= o.hi)) continue;
        next = at = r[j];
        const Quadratic crossing = fan_ ? o.K * c.q - c.K * o.q : o.q - c.q;
        double x[2];
        const int m = roots(crossing, x);
        for (int l = 0; l < m; ++l) if (x[l] > t && x[l] < at && x[l] >= o.lo) at = x[l];
      }
    }
    if (!(at > t)) break;
    t = at;
    if (t >= end) break;
  }
  if (current != live.size()) emit(live[current], start, steps >= kMaxSteps ? t : end, out);
}

// ---- Pieces: monotone spans with radius ratio <= 8/7 and capsule bounds ----
class Splitter final {
 public:
  Splitter(const std::vector<Record>& records, double floor) : records_(records), floor_(floor) {}
  void split(std::uint32_t index, std::vector<Piece>& out) const;

 private:
  double inverse(const Record& r, double a, double b, double value) const;
  void monotone(std::uint32_t index, double a, double b, std::vector<Piece>& out) const;
  void unimodal(std::uint32_t index, double a, double b, std::vector<Piece>& out) const;
  const std::vector<Record>& records_;
  double floor_;
};

double Splitter::inverse(const Record& r, double a, double b, double value) const {
  if (r.kind == RecordKind::line) return r.c[1] == 0 ? b : std::clamp((value - r.c[0]) / r.c[1], a, b);
  double roots_out[2];
  const int n = roots({r.c[0] - value * r.c[1], -value * r.c[2], r.c[0] - value * r.c[3]}, roots_out);
  double best = b, error = std::numeric_limits<double>::infinity();
  for (int i = 0; i < n; ++i) {
    const double e = std::max(a - roots_out[i], roots_out[i] - b);
    if (e < error) { error = e; best = std::clamp(roots_out[i], a, b); }
  }
  return best;
}

Point fan_tangent(const Record& r, double t) {
  const double Q = r.c[1] + t * (r.c[2] + t * r.c[3]), dQ = r.c[2] + 2 * r.c[3] * t;
  const double h = r.c[0] * (1 + t * t) / Q, dh = r.c[0] * (2 * t * Q - (1 + t * t) * dQ) / (Q * Q);
  const double s = 1 + t * t, cosine = (1 - t * t) / s, sine = 2 * t / s;
  const Point e2 = clockwise(r.axis);
  return dh * fan_direction(r.axis, t) + (h * 2 / s) * (-sine * r.axis + cosine * e2);
}

Piece make_piece(const Record& r, std::uint32_t index, double lo, double hi) {
  Piece p;
  p.record = index; p.lo = lo; p.hi = hi;
  p.hmax = std::max(record_radius(r, lo), record_radius(r, hi));
  p.c0 = record_center(r, lo); p.c2 = record_center(r, hi);
  double sag = 0;
  if (r.kind == RecordKind::fan) {
    // The centre path is a convex conic arc turning < pi/8: it lies in the
    // triangle of its end points and the intersection of its end tangents.
    const Point t0 = fan_tangent(r, lo), t2 = fan_tangent(r, hi), d = p.c2 - p.c0;
    const double den = cross(t0, t2), chord = length(d);
    const double lambda = std::abs(den) > 1e-12 * length(t0) * length(t2) ? cross(d, t2) / den : -1;
    auto distance = [&](Point x) {
      const double u = std::clamp(dot(x - p.c0, d) / std::max(dot(d, d), 1e-300), 0.0, 1.0);
      return length(x - p.c0 - u * d);
    };
    if (lambda > 0 && lambda * length(t0) < 4 * chord) sag = distance(p.c0 + lambda * t0);
    else sag = distance(record_center(r, 0.5 * (lo + hi))) + 0.25 * chord;
  }
  p.reach = p.hmax * (1 + 1e-9) + sag + 1e-12 * (std::abs(p.c0.x) + std::abs(p.c0.y) + p.hmax);
  return p;
}

void Splitter::monotone(std::uint32_t index, double a, double b, std::vector<Piece>& out) const {
  const Record& r = records_[index];
  const double ga = std::max(record_radius(r, a), floor_), gb = std::max(record_radius(r, b), floor_);
  const int n = int(std::clamp(std::ceil(std::abs(std::log(gb / ga)) / std::log(8.0 / 7.0)), 1.0, 64.0));
  double previous = a;
  for (int i = 1; i <= n; ++i) {
    const double t = i == n ? b : std::clamp(inverse(r, a, b, ga * std::pow(gb / ga, double(i) / n)), previous, b);
    if (t > previous) { out.push_back(make_piece(r, index, previous, t)); previous = t; }
  }
}

void Splitter::unimodal(std::uint32_t index, double a, double b, std::vector<Piece>& out) const {
  const Record& r = records_[index];
  if (r.kind == RecordKind::fan) {
    double roots_out[2];
    const int n = roots({-r.c[2], 2 * (r.c[1] - r.c[3]), r.c[2]}, roots_out);
    for (int i = 0; i < n; ++i)
      if (roots_out[i] > a && roots_out[i] < b) { monotone(index, a, roots_out[i], out); monotone(index, roots_out[i], b, out); return; }
  }
  monotone(index, a, b, out);
}

void Splitter::split(std::uint32_t index, std::vector<Piece>& out) const {
  const Record& r = records_[index];
  if (r.kind == RecordKind::line) { monotone(index, r.lo, r.hi, out); return; }
  const double a = 2 * std::atan(r.lo), b = 2 * std::atan(r.hi);
  const int n = int(std::clamp(std::ceil((b - a) / (kPi / 8)), 1.0, 16.0));
  double previous = r.lo;
  for (int i = 1; i <= n; ++i) {
    const double t = i == n ? r.hi : std::tan(0.5 * (a + (b - a) * double(i) / n));
    unimodal(index, previous, t, out);
    previous = t;
  }
}
}  // namespace

double record_radius(const Record& r, double t) noexcept {
  if (r.kind == RecordKind::line) return r.c[0] + r.c[1] * t;
  return r.c[0] * (1 + t * t) / (r.c[1] + t * (r.c[2] + t * r.c[3]));
}

Point record_center(const Record& r, double t) noexcept {
  if (r.kind == RecordKind::line) return r.origin + t * r.axis;
  return r.origin + record_radius(r, t) * fan_direction(r.axis, t);
}

double evaluate_record(const Record& r, double lo, double hi, Point p) noexcept {
  Quadratic g;
  double shift = 0;
  if (r.kind == RecordKind::line) {
    // |c(s)-p|^2 <= r(s)^2 in w = s - sp around p's projection sp.
    const Point d = p - r.origin;
    const double sp = dot(d, r.axis);
    const Point off = d - sp * r.axis;
    const double rp = r.c[0] + r.c[1] * sp;
    g = {dot(off, off) - rp * rp, -2 * rp * r.c[1], 1 - r.c[1] * r.c[1]};
    shift = sp;
  } else {
    // Disks through q: |q-p|^2 Q(t) + 2K((1-t^2)E1 + 2t E2) <= 0.
    const Point d = r.origin - p;
    const double D = dot(d, d), e1 = dot(r.axis, d), e2 = dot(clockwise(r.axis), d), K = r.c[0];
    g = {D * r.c[1] + 2 * K * e1, D * r.c[2] + 4 * K * e2, D * r.c[3] - 2 * K * e1};
  }
  double best = -1;
  if (poly(g, lo - shift) <= 0) best = std::max(best, record_radius(r, lo));
  if (poly(g, hi - shift) <= 0) best = std::max(best, record_radius(r, hi));
  double x[2];
  const int n = roots(g, x);
  for (int i = 0; i < n; ++i) {
    // A root just outside [lo, hi] (shift + root loses bits) still marks p on that
    // end disk's boundary: clamp it rather than lose the disk.
    const double t = shift + x[i], slack = 1e-12 * (std::abs(shift) + std::abs(x[i])) + 1e-300;
    if (t >= lo - slack && t <= hi + slack) best = std::max(best, record_radius(r, std::clamp(t, lo, hi)));
  }
  return best;
}

Medial build_medial(std::vector<Edge> edges, double radius_limit) {
  Medial medial;
  medial.radius_limit = radius_limit;
  medial.edges = std::move(edges);
  const auto n = std::uint32_t(medial.edges.size());
  if (n < 3 || !(radius_limit > 0)) return medial;
  // One envelope sweep per edge and per reflex vertex; each is O(n) per step.
  std::vector<std::vector<Record>> per_site(2 * std::size_t(n));
  parallel_work(per_site.size(), std::size_t(n) * n * 8, [&](std::size_t group) {
    Sweep(medial.edges, radius_limit).run(std::uint32_t(group), per_site[group]);
  });
  for (auto& site : per_site) medial.records.insert(medial.records.end(), site.begin(), site.end());
  const Splitter splitter(medial.records, radius_limit * 2e-4);
  std::vector<std::vector<Piece>> per_record(medial.records.size());
  parallel_work(per_record.size(), per_record.size() * 64, [&](std::size_t index) {
    splitter.split(std::uint32_t(index), per_record[index]);
  });
  for (auto& pieces : per_record) medial.pieces.insert(medial.pieces.end(), pieces.begin(), pieces.end());
  std::stable_sort(medial.pieces.begin(), medial.pieces.end(), [](const Piece& a, const Piece& b) { return a.hmax > b.hmax; });
  return medial;
}

}  // namespace vecto::core::thickness
