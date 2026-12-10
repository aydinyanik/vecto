#include "vecto/core/puppet_solver.hpp"

#include "vecto/core/portable_math.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

// GAME-061: SSE2 is part of every x86-64 CPU (no runtime detection needed); elsewhere the
// scalar loops run. Only plain IEEE operations are used, never a fused multiply-add.
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define VECTO_PUPPET_SSE2 1
#else
#define VECTO_PUPPET_SSE2 0
#endif

namespace vecto::core {
static_assert(sizeof(Point) == 2 * sizeof(double), "the SSE2 path stores a Point as two doubles");
namespace {
using geometry::SparseEntry;
// Twice the signed area of triangle abc; positive for counter-clockwise in y-up space.
// The same expression as Vecto's geometry::point_math::orientation, which the runtime
// cannot include.
double orientation(Point a, Point b, Point c) noexcept {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
// Runs task(i) for i below count through the runner, else serially in the caller.
template <class Task>
void run_parallel(const ParallelRunner& runner, std::size_t count, std::size_t work, Task& task) {
  if (!runner.run) {
    for (std::size_t i = 0; i < count; ++i) task(i);
    return;
  }
  const ParallelRunner::Task call = [](void* context, std::size_t index) { (*static_cast<Task*>(context))(index); };
  runner.run(runner.context, count, work, call, &task);
}
// How strongly a Bend or Advanced pin holds its neighbourhood's turn, against the
// mesh keeping its shape, and how far (in mesh spacings) that neighbourhood reaches.
constexpr double kTurnStrength = 12;
constexpr double kTurnReach = 1.6;
// Starch at full amount makes the mesh this many times stiffer at the pin.
constexpr double kStarchStrength = 60;
// Pull of the as-similar system toward rest, which settles the free turn and scale of
// an island held by one pin alone; islands that two pins or a turning pin settle get
// only a trace of it, for numerical safety.
constexpr double kRestBias = 1e-3;
constexpr double kTraceBias = 1e-9;
constexpr double kWeakAnchor = 1e-3;

std::uint64_t mix(std::uint64_t value, std::uint64_t part) noexcept {
  value ^= part + 0x9E3779B97F4A7C15ULL + (value << 6) + (value >> 2);
  return value;
}
std::uint64_t mix(std::uint64_t value, double part) noexcept { return mix(value, std::bit_cast<std::uint64_t>(part)); }

double falloff(double u) noexcept {
  if (u >= 1) return 0;
  const double v = 1 - u * u;
  return v * v;
}
Point centroid(const PuppetMesh& mesh, const std::array<std::uint32_t, 3>& t) noexcept {
  return {(mesh.rest[t[0]].x + mesh.rest[t[1]].x + mesh.rest[t[2]].x) / 3,
          (mesh.rest[t[0]].y + mesh.rest[t[1]].y + mesh.rest[t[2]].y) / 3};
}
// The pin's turn and scale as a row-major 2x2 matrix.
std::array<double, 4> turn_of(const PuppetMeshPin& pin) noexcept {
  const double radians = pin.rotation * std::numbers::pi / 180;
  const double c = portable::cos(radians) * pin.scale, s = portable::sin(radians) * pin.scale;
  return {c, -s, s, c};
}
// Deformation gradient of a triangle (row-major 2x2).
std::array<double, 4> gradient_of(const std::array<Point, 3>& g, const std::array<Point, 3>& x) noexcept {
  std::array<double, 4> j{};
  for (int k = 0; k < 3; ++k) {
    j[0] += x[std::size_t(k)].x * g[std::size_t(k)].x, j[1] += x[std::size_t(k)].x * g[std::size_t(k)].y;
    j[2] += x[std::size_t(k)].y * g[std::size_t(k)].x, j[3] += x[std::size_t(k)].y * g[std::size_t(k)].y;
  }
  return j;
}
}  // namespace

std::size_t PuppetSystem::bytes() const noexcept {
  std::size_t turn_bytes = 0;
  for (const auto& t : turns) turn_bytes += t.size() * 16 + 24;
  return unknown_of.size() * 4 + vertex_of.size() * 4 + weights.size() * 8 + gradients.size() * 48 + turn_bytes +
         anchored.size() + rigid.bytes() + similar.bytes();
}

std::uint64_t puppet_system_key(const PuppetMesh& mesh, std::span<const PuppetMeshPin> pins, PuppetEngine engine) noexcept {
  auto key = mix(mesh.fingerprint, std::uint64_t(engine));
  for (const auto& pin : pins) {
    key = mix(mix(mix(key, std::uint64_t(pin.type)), pin.rest.x), pin.rest.y);
    if (pin.type == PuppetPinType::starch) key = mix(mix(key, pin.amount), pin.extent);
  }
  return key;
}

std::shared_ptr<const PuppetSystem> build_puppet_system(std::shared_ptr<const PuppetMesh> mesh,
                                                        std::span<const PuppetMeshPin> pins, PuppetEngine engine,
                                                        std::span<const float> field_stiffness) {
  auto system = std::make_shared<PuppetSystem>();
  system->key = puppet_system_key(*mesh, pins, engine);
  const auto& m = *mesh;
  const auto n = m.rest.size();
  system->mesh = std::move(mesh);
  system->weights.resize(m.triangles.size());
  system->gradients.resize(m.triangles.size());
  system->turns.resize(m.triangles.size());
  for (std::size_t t = 0; t < m.triangles.size(); ++t) {
    const auto& v = m.triangles[t];
    const Point p0 = m.rest[v[0]], p1 = m.rest[v[1]], p2 = m.rest[v[2]];
    const Point e1{p1.x - p0.x, p1.y - p0.y}, e2{p2.x - p0.x, p2.y - p0.y};
    const double det = e1.x * e2.y - e2.x * e1.y;
    if (!(det > 0)) continue;  // weight stays 0: a sliver carries no energy
    const Point g1{e2.y / det, -e2.x / det}, g2{-e1.y / det, e1.x / det};
    system->gradients[t] = {Point{-g1.x - g2.x, -g1.y - g2.y}, g1, g2};
    double stiffness = 1 + (t < field_stiffness.size() ? kStarchStrength * field_stiffness[t] : 0.0);
    for (const auto& pin : pins)
      if (pin.type == PuppetPinType::starch && pin.extent > 0) {
        const Point c = centroid(m, v);
        stiffness += kStarchStrength * pin.amount * falloff(portable::length(c.x - pin.rest.x, c.y - pin.rest.y) / pin.extent);
      }
    system->weights[t] = 0.5 * det * stiffness;
  }
  // Islands driven by a pin, and how each pin holds the mesh.
  std::vector<std::uint32_t> places(m.components, 0), turns(m.components, 0);
  const auto island = [&](const PuppetMeshPin& pin) { return m.vertex_component[m.triangles[pin.where.triangle][0]]; };
  for (const auto& pin : pins) {
    if (puppet_pin_places(pin.type)) ++places[island(pin)];
    if (puppet_pin_turns(pin.type)) ++turns[island(pin)];
  }
  system->bias.resize(m.components);
  for (std::uint32_t c = 0; c < m.components; ++c)
    system->bias[c] = places[c] >= 2 || turns[c] ? kTraceBias : kRestBias;
  system->anchored.resize(pins.size(), 0);
  const double reach = kTurnReach * m.spacing;
  for (std::size_t p = 0; p < pins.size(); ++p) {
    const auto& pin = pins[p];
    if (puppet_pin_places(pin.type)) system->anchored[p] = 1;
    else if (puppet_pin_turns(pin.type) && !places[island(pin)]) system->anchored[p] = 2;
    if (!puppet_pin_turns(pin.type)) continue;
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
      const Point c = centroid(m, m.triangles[t]);
      double factor = kTurnStrength * falloff(portable::length(c.x - pin.rest.x, c.y - pin.rest.y) / reach);
      if (t == pin.where.triangle) factor = std::max(factor, kTurnStrength);
      if (factor > 0) system->turns[t].push_back({std::uint32_t(p), factor});
    }
  }
  system->unknown_of.assign(n, -1);
  for (std::uint32_t v = 0; v < n; ++v)
    if (places[m.vertex_component[v]] || turns[m.vertex_component[v]]) {
      system->unknown_of[v] = std::int32_t(system->vertex_of.size());
      system->vertex_of.push_back(v);
    }
  const auto unknowns = system->vertex_of.size();
  if (unknowns == 0) return system;

  std::vector<SparseEntry> rigid, similar;
  rigid.reserve(m.triangles.size() * 6 + pins.size() * 6);
  similar.reserve(m.triangles.size() * 36 + pins.size() * 12);
  std::vector<double> diagonal(unknowns, 0);
  for (std::size_t t = 0; t < m.triangles.size(); ++t) {
    const auto w = system->weights[t];
    if (!(w > 0) || system->unknown_of[m.triangles[t][0]] < 0) continue;
    double turn = 0;
    for (const auto& [pin, factor] : system->turns[t]) turn += factor;
    const auto& g = system->gradients[t];
    const double bias = system->bias[m.vertex_component[m.triangles[t][0]]];
    std::array<std::uint32_t, 3> u{};
    for (int k = 0; k < 3; ++k) u[std::size_t(k)] = std::uint32_t(system->unknown_of[m.triangles[t][std::size_t(k)]]);
    // As-similar-as-possible: the non-conformal part of the gradient, (a - d, b + c).
    std::array<double, 6> c1{}, c2{};
    for (int k = 0; k < 3; ++k) {
      c1[std::size_t(2 * k)] = g[std::size_t(k)].x, c1[std::size_t(2 * k + 1)] = -g[std::size_t(k)].y;
      c2[std::size_t(2 * k)] = g[std::size_t(k)].y, c2[std::size_t(2 * k + 1)] = g[std::size_t(k)].x;
    }
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b <= a; ++b) {
        const double dot = g[std::size_t(a)].x * g[std::size_t(b)].x + g[std::size_t(a)].y * g[std::size_t(b)].y;
        const double value = w * (1 + turn) * dot;
        rigid.push_back({u[std::size_t(a)], u[std::size_t(b)], value});
        if (a == b) diagonal[u[std::size_t(a)]] += value;
        const double blocks = w * (bias + turn) * dot;
        for (int r = 0; r < 2; ++r)
          similar.push_back({2 * u[std::size_t(a)] + std::uint32_t(r), 2 * u[std::size_t(b)] + std::uint32_t(r), blocks});
      }
    for (int a = 0; a < 6; ++a)
      for (int b = 0; b <= a; ++b) {
        const double value = w * (c1[std::size_t(a)] * c1[std::size_t(b)] + c2[std::size_t(a)] * c2[std::size_t(b)]);
        if (value != 0)
          similar.push_back({2 * u[std::size_t(a / 2)] + std::uint32_t(a % 2), 2 * u[std::size_t(b / 2)] + std::uint32_t(b % 2), value});
      }
  }
  double mean = 0;
  for (const auto d : diagonal) mean += d;
  mean = unknowns ? mean / double(unknowns) : 1;
  system->penalty = 1e6 * std::max(mean, 1e-12);
  for (std::size_t p = 0; p < pins.size(); ++p) {
    if (!system->anchored[p]) continue;
    const double weight = system->penalty * (system->anchored[p] == 2 ? kWeakAnchor : 1.0);
    const auto& tri = m.triangles[pins[p].where.triangle];
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b <= a; ++b) {
        const auto ua = std::uint32_t(system->unknown_of[tri[std::size_t(a)]]);
        const auto ub = std::uint32_t(system->unknown_of[tri[std::size_t(b)]]);
        const double value = weight * pins[p].where.weights[std::size_t(a)] * pins[p].where.weights[std::size_t(b)];
        rigid.push_back({ua, ub, value});
        for (std::uint32_t r = 0; r < 2; ++r) similar.push_back({2 * ua + r, 2 * ub + r, value});
      }
  }
  std::vector<Point> positions(unknowns), doubled(2 * unknowns);
  for (std::size_t k = 0; k < unknowns; ++k) {
    positions[k] = m.rest[system->vertex_of[k]];
    doubled[2 * k] = doubled[2 * k + 1] = positions[k];
  }
  if (engine == PuppetEngine::rigid && !system->rigid.factor(unknowns, rigid, positions)) return {};
  if (!system->similar.factor(2 * unknowns, similar, doubled)) return {};
  return system;
}

void puppet_pose_linear(const PuppetSystem& system, PuppetPose& pose) {
  PuppetWorkspace workspace;
  puppet_pose_linear(system, pose, workspace);
}

void puppet_pose_linear(const PuppetSystem& system, PuppetPose& pose, PuppetWorkspace& workspace) {
  const auto& m = *system.mesh;
  pose.linear.assign(m.rest.size(), {1, 0, 0, 1});
  auto& area = workspace.area;
  auto& sum = workspace.sum;
  area.assign(m.rest.size(), 0.0);
  sum.assign(m.rest.size(), {0, 0, 0, 0});
  for (std::size_t t = 0; t < m.triangles.size(); ++t) {
    const auto w = system.weights[t];
    const auto& v = m.triangles[t];
    if (!(w > 0)) continue;
    const auto j = gradient_of(system.gradients[t], {pose.positions[v[0]], pose.positions[v[1]], pose.positions[v[2]]});
    const double a = orientation(m.rest[v[0]], m.rest[v[1]], m.rest[v[2]]);
    for (const auto corner : v) {
      area[corner] += a;
      for (int k = 0; k < 4; ++k) sum[corner][std::size_t(k)] += a * j[std::size_t(k)];
    }
  }
  for (std::size_t v = 0; v < m.rest.size(); ++v)
    if (area[v] > 0)
      for (int k = 0; k < 4; ++k) pose.linear[v][std::size_t(k)] = sum[v][std::size_t(k)] / area[v];
}

PuppetPose solve_puppet(const PuppetSystem& system, std::span<const PuppetMeshPin> pins, PuppetEngine engine,
                        std::uint32_t refinement, const ParallelRunner& runner) {
  PuppetWorkspace workspace;
  PuppetPose pose;
  solve_puppet(system, pins, engine, refinement, workspace, pose, runner);
  return pose;
}

void solve_puppet(const PuppetSystem& system, std::span<const PuppetMeshPin> pins, PuppetEngine engine,
                  std::uint32_t refinement, PuppetWorkspace& workspace, PuppetPose& pose, const ParallelRunner& runner) {
  const auto& m = *system.mesh;
  pose.positions.assign(m.rest.begin(), m.rest.end());
  pose.linear.assign(m.rest.size(), {1, 0, 0, 1});
  pose.pins.clear();
  pose.pin_reach = 0;
  const auto unknowns = system.vertex_of.size();
  if (unknowns == 0 || pins.size() != system.anchored.size()) return;
  auto& turn = workspace.turn;
  turn.resize(pins.size());
  for (std::size_t p = 0; p < pins.size(); ++p) turn[p] = turn_of(pins[p]);
  const auto target = [&](std::size_t p) { return system.anchored[p] == 2 ? pins[p].rest : pins[p].position; };
  const auto penalty = [&](std::size_t p) {
    return system.penalty * (system.anchored[p] == 2 ? kWeakAnchor : 1.0);
  };

  // As-similar-as-possible start (the Flexible result).
  auto& z = workspace.similar;
  z.assign(2 * unknowns, 0.0);
  for (std::size_t t = 0; t < m.triangles.size(); ++t) {
    const auto w = system.weights[t];
    if (!(w > 0) || system.unknown_of[m.triangles[t][0]] < 0) continue;
    const double bias = system.bias[m.vertex_component[m.triangles[t][0]]];
    std::array<double, 4> held{bias, 0, 0, bias};
    for (const auto& [pin, factor] : system.turns[t])
      for (int k = 0; k < 4; ++k) held[std::size_t(k)] += factor * turn[pin][std::size_t(k)];
    const auto& g = system.gradients[t];
    for (int k = 0; k < 3; ++k) {
      const auto u = std::size_t(system.unknown_of[m.triangles[t][std::size_t(k)]]);
      z[2 * u] += w * (g[std::size_t(k)].x * held[0] + g[std::size_t(k)].y * held[1]);
      z[2 * u + 1] += w * (g[std::size_t(k)].x * held[2] + g[std::size_t(k)].y * held[3]);
    }
  }
  for (std::size_t p = 0; p < pins.size(); ++p) {
    if (!system.anchored[p]) continue;
    const auto& tri = m.triangles[pins[p].where.triangle];
    const Point d = target(p);
    for (int k = 0; k < 3; ++k) {
      const auto u = std::size_t(system.unknown_of[tri[std::size_t(k)]]);
      const double weight = penalty(p) * pins[p].where.weights[std::size_t(k)];
      z[2 * u] += weight * d.x, z[2 * u + 1] += weight * d.y;
    }
  }
  workspace.scratch[0].resize(z.size());
  system.similar.solve(z, workspace.scratch[0]);
  for (std::size_t k = 0; k < unknowns; ++k) pose.positions[system.vertex_of[k]] = {z[2 * k], z[2 * k + 1]};

  // As-rigid-as-possible refinement: fit each triangle's rotation, then re-solve. The
  // pins' right-hand side and each triangle's held turn stay fixed through the passes.
  if (engine == PuppetEngine::rigid && system.rigid.size() == unknowns) {
    auto& anchor = workspace.anchor;
    for (auto& side : anchor) side.assign(unknowns, 0.0);
    for (std::size_t p = 0; p < pins.size(); ++p) {
      if (!system.anchored[p]) continue;
      const auto& tri = m.triangles[pins[p].where.triangle];
      const Point d = target(p);
      for (int k = 0; k < 3; ++k) {
        const auto u = std::size_t(system.unknown_of[tri[std::size_t(k)]]);
        const double weight = penalty(p) * pins[p].where.weights[std::size_t(k)];
        anchor[0][u] += weight * d.x, anchor[1][u] += weight * d.y;
      }
    }
    auto& active = workspace.active;
    auto& index = workspace.index;
    active.clear();
    index.clear();
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
      if (!(system.weights[t] > 0) || system.unknown_of[m.triangles[t][0]] < 0) continue;
      PuppetWorkspace::Triangle entry{m.triangles[t], {}, {0, 0, 0, 0}};
      for (int k = 0; k < 3; ++k) entry.unknown[std::size_t(k)] = std::uint32_t(system.unknown_of[m.triangles[t][std::size_t(k)]]);
      for (const auto& [pin, factor] : system.turns[t])
        for (int k = 0; k < 4; ++k) entry.held[std::size_t(k)] += factor * turn[pin][std::size_t(k)];
      active.push_back(entry);
      index.push_back(t);
    }
    // Per triangle corner: its share of the right-hand side, written in parallel.
    auto& shares = workspace.shares;
    shares.resize(active.size());
    constexpr std::size_t kChunk = 512;
    const auto chunks = (active.size() + kChunk - 1) / kChunk;
    auto& b = workspace.sides;
    for (auto& scratch : workspace.scratch) scratch.resize(unknowns);
#if VECTO_PUPPET_SSE2
    // GAME-061: two triangles at once, one per SSE2 lane: every lane computes the expressions
    // of the scalar loop below, operation for operation (no fused multiply-add), so the shares
    // are the same bits.
    const auto fit_two = [&](std::size_t i) {
      const auto& ta = active[i];
      const auto& tb = active[i + 1];
      const auto& ga = system.gradients[index[i]];
      const auto& gb = system.gradients[index[i + 1]];
      const auto lanes = [](double lane0, double lane1) { return _mm_set_pd(lane1, lane0); };
      __m128d j0 = _mm_setzero_pd(), j1 = _mm_setzero_pd(), j2 = _mm_setzero_pd(), j3 = _mm_setzero_pd();
      for (std::size_t k = 0; k < 3; ++k) {
        const Point pa = pose.positions[ta.vertex[k]], pb = pose.positions[tb.vertex[k]];
        const __m128d xx = lanes(pa.x, pb.x), xy = lanes(pa.y, pb.y);
        const __m128d gx = lanes(ga[k].x, gb[k].x), gy = lanes(ga[k].y, gb[k].y);
        j0 = _mm_add_pd(j0, _mm_mul_pd(xx, gx)), j1 = _mm_add_pd(j1, _mm_mul_pd(xx, gy));
        j2 = _mm_add_pd(j2, _mm_mul_pd(xy, gx)), j3 = _mm_add_pd(j3, _mm_mul_pd(xy, gy));
      }
      const __m128d cx = _mm_add_pd(j0, j3), sx = _mm_sub_pd(j2, j1);
      const __m128d r = _mm_sqrt_pd(_mm_add_pd(_mm_mul_pd(cx, cx), _mm_mul_pd(sx, sx)));
      const __m128d valid = _mm_cmpgt_pd(r, _mm_set1_pd(1e-300));
      const __m128d c = _mm_or_pd(_mm_and_pd(valid, _mm_div_pd(cx, r)), _mm_andnot_pd(valid, _mm_set1_pd(1.0)));
      const __m128d sn = _mm_and_pd(valid, _mm_div_pd(sx, r));
      const __m128d negative_sn = _mm_xor_pd(sn, _mm_set1_pd(-0.0));
      const __m128d held0 = _mm_add_pd(c, lanes(ta.held[0], tb.held[0]));
      const __m128d held1 = _mm_add_pd(negative_sn, lanes(ta.held[1], tb.held[1]));
      const __m128d held2 = _mm_add_pd(sn, lanes(ta.held[2], tb.held[2]));
      const __m128d held3 = _mm_add_pd(c, lanes(ta.held[3], tb.held[3]));
      const __m128d w = lanes(system.weights[index[i]], system.weights[index[i + 1]]);
      for (std::size_t k = 0; k < 3; ++k) {
        const __m128d gx = lanes(ga[k].x, gb[k].x), gy = lanes(ga[k].y, gb[k].y);
        const __m128d share_x = _mm_mul_pd(w, _mm_add_pd(_mm_mul_pd(gx, held0), _mm_mul_pd(gy, held1)));
        const __m128d share_y = _mm_mul_pd(w, _mm_add_pd(_mm_mul_pd(gx, held2), _mm_mul_pd(gy, held3)));
        _mm_storeu_pd(&shares[i][k].x, _mm_unpacklo_pd(share_x, share_y));
        _mm_storeu_pd(&shares[i + 1][k].x, _mm_unpackhi_pd(share_x, share_y));
      }
    };
#endif
    auto fit = [&](std::size_t chunk) {
      std::size_t first = chunk * kChunk;
#if VECTO_PUPPET_SSE2
      for (; first + 1 < std::min(active.size(), (chunk + 1) * kChunk); first += 2) fit_two(first);
#endif
      for (std::size_t i = first; i < std::min(active.size(), (chunk + 1) * kChunk); ++i) {
        const auto& tri = active[i];
        const auto t = index[i];
        const auto& g = system.gradients[t];
        const auto j = gradient_of(g, {pose.positions[tri.vertex[0]], pose.positions[tri.vertex[1]], pose.positions[tri.vertex[2]]});
        // The closest rotation of a 2x2 map, without trigonometry.
        const double cx = j[0] + j[3], sx = j[2] - j[1], r = portable::length(cx, sx);
        const double c = r > 1e-300 ? cx / r : 1.0, sn = r > 1e-300 ? sx / r : 0.0;
        const std::array<double, 4> held{c + tri.held[0], -sn + tri.held[1], sn + tri.held[2], c + tri.held[3]};
        const double w = system.weights[t];
        for (std::size_t k = 0; k < 3; ++k)
          shares[i][k] = {w * (g[k].x * held[0] + g[k].y * held[1]), w * (g[k].x * held[2] + g[k].y * held[3])};
      }
    };
    auto solve_side = [&](std::size_t r) { system.rigid.solve(b[r], workspace.scratch[r]); };
    for (std::uint32_t iteration = 0; iteration < std::max<std::uint32_t>(1, refinement); ++iteration) {
      run_parallel(runner, chunks, active.size() * 48, fit);
      for (std::size_t r = 0; r < 2; ++r) b[r].assign(anchor[r].begin(), anchor[r].end());
      for (std::size_t i = 0; i < active.size(); ++i)
        for (std::size_t k = 0; k < 3; ++k) {
          b[0][active[i].unknown[k]] += shares[i][k].x;
          b[1][active[i].unknown[k]] += shares[i][k].y;
        }
      if (runner.run) {
        run_parallel(runner, 2, system.rigid.nonzeros() * 4, solve_side);
      } else {
        // GAME-061: without a parallel runner both sides go through one sweep (same bits).
        workspace.scratch[0].resize(2 * unknowns);
        system.rigid.solve_pair(b[0], b[1], workspace.scratch[0]);
      }
      for (std::size_t k = 0; k < unknowns; ++k) pose.positions[system.vertex_of[k]] = {b[0][k], b[1][k]};
    }
  }

  puppet_pose_linear(system, pose, workspace);
}

namespace {
Point smooth_map(const PuppetMesh& mesh, const PuppetPose& pose, Point rest) noexcept;
}  // namespace

void puppet_hold_pins(const PuppetMesh& mesh, PuppetPose& pose, std::span<const std::array<Point, 2>> targets) {
  pose.pins.clear();
  pose.pin_reach = mesh.spacing;
  for (const auto& [rest, target] : targets) {
    const auto mapped = smooth_map(mesh, pose, rest);
    pose.pins.push_back({rest, Point{target.x - mapped.x, target.y - mapped.y}});
  }
}

Point puppet_map_point(const PuppetMesh& mesh, const PuppetPose& pose, Point rest) noexcept {
  auto result = smooth_map(mesh, pose, rest);
  if (pose.pin_reach > 0)
    for (const auto& [at, offset] : pose.pins) {
      const double u = portable::length(rest.x - at.x, rest.y - at.y) / pose.pin_reach;
      if (u >= 1) continue;
      const double v = 1 - u * u, w = v * v;
      result.x += offset.x * w, result.y += offset.y * w;
    }
  return result;
}

namespace {
Point smooth_map(const PuppetMesh& mesh, const PuppetPose& pose, Point rest) noexcept {
  const auto follow = [&](std::uint32_t v) {
    const auto& l = pose.linear[v];
    const Point d{rest.x - mesh.rest[v].x, rest.y - mesh.rest[v].y};
    return Point{pose.positions[v].x + l[0] * d.x + l[1] * d.y, pose.positions[v].y + l[2] * d.x + l[3] * d.y};
  };
  if (const auto at = mesh.locate(rest)) {
    Point result{};
    for (int k = 0; k < 3; ++k) {
      const Point q = follow(mesh.triangles[at->triangle][std::size_t(k)]);
      result.x += at->weights[std::size_t(k)] * q.x, result.y += at->weights[std::size_t(k)] * q.y;
    }
    return result;
  }
  const auto along = [&](const PuppetBoundaryPoint& edge) {
    const Point a = follow(edge.a), b = follow(edge.b);
    return Point{a.x + (b.x - a.x) * edge.t, a.y + (b.y - a.y) * edge.t};
  };
  const auto nearest = mesh.nearest_boundary(rest);
  if (!nearest) return rest;
  // Off the mesh, the outline within a band beyond the nearest point blends in, the band
  // shrinking to nothing at the outline. The map then stays continuous where the nearest
  // outline point jumps (between islands, across concave gaps), so paths refit and image
  // frames warp without tearing.
  const double band = std::min(nearest->distance, 3 * mesh.spacing);
  if (!(band > 0)) return along(*nearest);
  Point sum{};
  double total = 0;
  auto add = [&](const PuppetBoundaryPoint& edge) {
    const double u = (edge.distance - nearest->distance) / band;
    if (u >= 1) return;
    const double w = (1 - u) * (1 - u);
    const Point q = along(edge);
    sum.x += w * q.x, sum.y += w * q.y, total += w;
  };
  mesh.boundary_near(rest, nearest->distance, nearest->distance + band, add);
  return total > 0 ? Point{sum.x / total, sum.y / total} : along(*nearest);
}
}  // namespace

std::optional<Point> puppet_rest_point(const PuppetMesh& mesh, const PuppetPose& pose, Point posed) noexcept {
  std::optional<Point> best;
  double best_minimum = -1e-9;
  for (const auto& v : mesh.triangles) {
    const Point a = pose.positions[v[0]], b = pose.positions[v[1]], c = pose.positions[v[2]];
    const double area = orientation(a, b, c);
    if (area == 0) continue;
    const std::array<double, 3> w{orientation(b, c, posed) / area, orientation(c, a, posed) / area,
                                  orientation(a, b, posed) / area};
    const double minimum = std::min({w[0], w[1], w[2]});
    if (minimum < best_minimum) continue;
    best_minimum = minimum;
    best = Point{w[0] * mesh.rest[v[0]].x + w[1] * mesh.rest[v[1]].x + w[2] * mesh.rest[v[2]].x,
                 w[0] * mesh.rest[v[0]].y + w[1] * mesh.rest[v[1]].y + w[2] * mesh.rest[v[2]].y};
  }
  return best;
}
}  // namespace vecto::core
