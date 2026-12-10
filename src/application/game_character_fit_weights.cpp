// GAME-013: the weight fit of pose-driven corrections (docs/plans/game-character-runtime.md
// section 4.2, step 1). For each render vertex, up to four Bones of its binding, nearest by
// distance to their rest segments, get non-negative weights summing to one so that linear
// skinning matches Vecto's Mesh result (the runtime's Live Mesh) best over a pose set: every
// Action frame and a sweep of each joint. Each vertex is a small least-squares problem with
// an equality constraint; every subset of the candidates is solved and the best one whose
// weights are all non-negative wins (at most 15 subsets of 4).
#include "game_character_fit_weights.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace vecto::application::corrections {

namespace rt = vecto_runtime;

Affine compose(const Affine& m, const Affine& n) noexcept {
  return {m[0] * n[0] + m[2] * n[1],
          m[1] * n[0] + m[3] * n[1],
          m[0] * n[2] + m[2] * n[3],
          m[1] * n[2] + m[3] * n[3],
          m[0] * n[4] + m[2] * n[5] + m[4],
          m[1] * n[4] + m[3] * n[5] + m[5]};
}

Affine inverse(const Affine& m) noexcept {
  const double det = m[0] * m[3] - m[1] * m[2];
  if (!(std::abs(det) > 0) || !std::isfinite(det)) return {1, 0, 0, 1, 0, 0};
  const double a = m[3] / det;
  const double b = -m[1] / det;
  const double c = -m[2] / det;
  const double d = m[0] / det;
  return {a, b, c, d, -(a * m[4] + c * m[5]), -(b * m[4] + d * m[5])};
}

Point2 apply(const Affine& m, double x, double y) noexcept {
  return {m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]};
}

bool sample_pose(rt::Instance& instance, rt::Pose& scratch, std::uint32_t action, double frame,
                 std::span<const FitMesh> meshes, PoseSample& out) {
  const auto& character = instance.character();
  instance.set_action_index(action);
  instance.set_frame(frame);
  instance.mixer().clear();
  instance.pose(scratch);
  const std::uint32_t nodes = character.node_count();
  out.carried.resize(nodes);
  out.joint.resize(nodes);
  for (std::uint32_t node = 0; node < nodes; ++node) instance.node_frames(node, out.carried[node].data(), out.joint[node].data());
  out.vertices.resize(meshes.size());
  for (std::size_t m = 0; m < meshes.size(); ++m) {
    const rt::DrawItem* drawn = nullptr;
    for (const auto& draw : scratch.draws()) {
      const auto attachment = character.attachment(draw.attachment);
      if (attachment.kind == static_cast<std::uint32_t>(rt::AttachmentKind::mesh) && attachment.data == meshes[m].mesh)
        drawn = &draw;
    }
    if (!drawn || drawn->index_count == 0) return false;
    std::uint32_t first = scratch.indices()[drawn->first_index];
    for (std::uint32_t i = 0; i < drawn->index_count; ++i) first = std::min(first, scratch.indices()[drawn->first_index + i]);
    const auto count = meshes[m].rest.size();
    if (first + count > scratch.vertices().size()) return false;
    auto& row = out.vertices[m];
    row.resize(count);
    for (std::size_t v = 0; v < count; ++v) {
      const auto& vertex = scratch.vertices()[first + v];
      row[v] = {static_cast<double>(vertex.x), static_cast<double>(vertex.y)};
    }
  }
  return true;
}

Point2 skin(const FitMesh& mesh, std::size_t, const PoseSample& pose, std::size_t vertex, double dx, double dy,
            std::array<double, 4>* linear) noexcept {
  const double x = mesh.rest[vertex][0] + dx;
  const double y = mesh.rest[vertex][1] + dy;
  double px = 0;
  double py = 0;
  double total = 0;
  std::array<double, 4> part{0, 0, 0, 0};
  for (std::size_t k = 0; k < 4; ++k) {
    const auto bone = mesh.influences[vertex][k];
    const double weight = mesh.weights[vertex][k];
    if (bone == 0xFF || weight == 0.0) continue;
    const auto map = compose(pose.carried[mesh.bones[bone]], mesh.binds[bone]);
    const auto moved = apply(map, x, y);
    px += weight * moved[0];
    py += weight * moved[1];
    for (std::size_t e = 0; e < 4; ++e) part[e] += weight * map[e];
    total += weight;
  }
  // The share below one stays with the binding space, as in the runtime.
  const double held = std::max(0.0, 1.0 - total);
  if (held > 0) {
    const auto& space = pose.carried[mesh.node];
    const auto moved = apply(space, x, y);
    px += held * moved[0];
    py += held * moved[1];
    for (std::size_t e = 0; e < 4; ++e) part[e] += held * space[e];
  }
  if (linear) *linear = part;
  return {px, py};
}

namespace {

// Distance from `p` to the segment from `a` to `b`.
double segment_distance(const Point2& p, const Point2& a, const Point2& b) noexcept {
  const double ex = b[0] - a[0];
  const double ey = b[1] - a[1];
  const double length = ex * ex + ey * ey;
  double t = length > 0 ? ((p[0] - a[0]) * ex + (p[1] - a[1]) * ey) / length : 0.0;
  t = std::clamp(t, 0.0, 1.0);
  const double dx = p[0] - (a[0] + t * ex);
  const double dy = p[1] - (a[1] + t * ey);
  return std::sqrt(dx * dx + dy * dy);
}

// Solves the n × n system `a` x = `b` in place (partial pivoting). False when singular.
bool solve(std::vector<double>& a, std::vector<double>& b, std::size_t n) {
  double largest = 0;
  for (const double value : a) largest = std::max(largest, std::abs(value));
  if (!(largest > 0)) return false;
  for (std::size_t column = 0; column < n; ++column) {
    std::size_t pivot = column;
    for (std::size_t row = column + 1; row < n; ++row)
      if (std::abs(a[row * n + column]) > std::abs(a[pivot * n + column])) pivot = row;
    if (!(std::abs(a[pivot * n + column]) > largest * 1e-14)) return false;
    if (pivot != column) {
      for (std::size_t k = 0; k < n; ++k) std::swap(a[column * n + k], a[pivot * n + k]);
      std::swap(b[column], b[pivot]);
    }
    for (std::size_t row = column + 1; row < n; ++row) {
      const double factor = a[row * n + column] / a[column * n + column];
      if (factor == 0.0) continue;
      for (std::size_t k = column; k < n; ++k) a[row * n + k] -= factor * a[column * n + k];
      b[row] -= factor * b[column];
    }
  }
  for (std::size_t column = n; column-- > 0;) {
    double value = b[column];
    for (std::size_t k = column + 1; k < n; ++k) value -= a[column * n + k] * b[k];
    b[column] = value / a[column * n + column];
  }
  return true;
}

}  // namespace

void fit_weights(FitMesh& mesh, std::size_t mesh_index, std::span<const PoseSample> poses) {
  const std::size_t bones = mesh.bones.size();
  std::vector<std::array<Point2, 2>> segments(bones);
  for (std::size_t b = 0; b < bones; ++b) {
    const auto to_space = inverse(mesh.binds[b]);
    segments[b] = {apply(to_space, 0, 0), apply(to_space, mesh.lengths[b], 0)};
  }
  std::vector<Affine> maps(bones);
  mesh.influences.assign(mesh.rest.size(), {0xFF, 0xFF, 0xFF, 0xFF});
  mesh.weights.assign(mesh.rest.size(), {0, 0, 0, 0});
  std::vector<std::size_t> order(bones);
  for (std::size_t v = 0; v < mesh.rest.size(); ++v) {
    const auto& p = mesh.rest[v];
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
      return segment_distance(p, segments[a][0], segments[a][1]) < segment_distance(p, segments[b][0], segments[b][1]);
    });
    const std::size_t m = std::min<std::size_t>(4, bones);
    // Normal equations over every pose: G = Σ AᵀA, h = Σ Aᵀt, A's columns the vertex moved
    // rigidly with each candidate.
    std::array<double, 16> g{};
    std::array<double, 4> h{};
    for (const auto& pose : poses) {
      std::array<Point2, 4> columns{};
      for (std::size_t k = 0; k < m; ++k)
        columns[k] = apply(compose(pose.carried[mesh.bones[order[k]]], mesh.binds[order[k]]), p[0], p[1]);
      const auto& target = pose.vertices[mesh_index][v];
      for (std::size_t k = 0; k < m; ++k) {
        h[k] += columns[k][0] * target[0] + columns[k][1] * target[1];
        for (std::size_t l = 0; l < m; ++l) g[k * 4 + l] += columns[k][0] * columns[l][0] + columns[k][1] * columns[l][1];
      }
    }
    double trace = 0;
    for (std::size_t k = 0; k < m; ++k) trace += g[k * 4 + k];
    const double ridge = trace > 0 ? trace * 1e-12 : 1e-12;
    double best = std::numeric_limits<double>::infinity();
    std::array<double, 4> chosen{1, 0, 0, 0};
    for (unsigned subset = 1; subset < (1u << m); ++subset) {
      std::vector<std::size_t> members;
      for (std::size_t k = 0; k < m; ++k)
        if (subset & (1u << k)) members.push_back(k);
      const std::size_t s = members.size();
      // KKT system of min wᵀGw − 2hᵀw subject to Σw = 1.
      std::vector<double> a((s + 1) * (s + 1), 0.0);
      std::vector<double> b(s + 1, 0.0);
      for (std::size_t i = 0; i < s; ++i) {
        for (std::size_t j = 0; j < s; ++j) a[i * (s + 1) + j] = 2 * g[members[i] * 4 + members[j]];
        a[i * (s + 1) + i] += 2 * ridge;
        a[i * (s + 1) + s] = 1;
        a[s * (s + 1) + i] = 1;
        b[i] = 2 * h[members[i]];
      }
      b[s] = 1;
      if (!solve(a, b, s + 1)) continue;
      bool feasible = true;
      for (std::size_t i = 0; i < s; ++i) feasible = feasible && b[i] >= 0.0 && std::isfinite(b[i]);
      if (!feasible) continue;
      std::array<double, 4> w{0, 0, 0, 0};
      for (std::size_t i = 0; i < s; ++i) w[members[i]] = b[i];
      double objective = 0;
      for (std::size_t k = 0; k < m; ++k) {
        objective -= 2 * h[k] * w[k];
        for (std::size_t l = 0; l < m; ++l) objective += w[k] * g[k * 4 + l] * w[l];
      }
      if (objective < best) {
        best = objective;
        chosen = w;
      }
    }
    // Strongest first, rounded to the stored 32-bit floats, never totalling more than one.
    std::array<std::size_t, 4> rank{0, 1, 2, 3};
    std::ranges::stable_sort(rank, [&](std::size_t a, std::size_t b) { return chosen[a] > chosen[b]; });
    double total = 0;
    for (std::size_t k = 0; k < m; ++k) total += static_cast<double>(static_cast<float>(chosen[k]));
    const double scale = total > 1.0 ? 1.0 / total : 1.0;
    std::size_t used = 0;
    for (std::size_t r = 0; r < m; ++r) {
      const auto k = rank[r];
      const auto weight = static_cast<float>(chosen[k] * scale);
      if (!(weight > 1e-6F)) continue;
      mesh.influences[v][used] = static_cast<std::uint8_t>(order[k]);
      mesh.weights[v][used] = weight;
      ++used;
    }
  }
}

}  // namespace vecto::application::corrections
