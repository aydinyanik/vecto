#include "particles_3d_kaleidoscope.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
namespace vecto::renderer::particles3d {
namespace {
// Row-major 4x4 transforms acting on column points, as core::SpatialMatrix.
using Matrix = std::array<double, 16>;
// A half-space n.x + d >= 0 as a row vector (n, d).
using Plane = std::array<double, 4>;
constexpr Matrix kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

Matrix multiply(const Matrix& a, const Matrix& b) {
  Matrix result{};
  for (int row = 0; row < 4; ++row)
    for (int column = 0; column < 4; ++column) {
      double sum = 0;
      for (int k = 0; k < 4; ++k) sum += a[row * 4 + k] * b[k * 4 + column];
      result[row * 4 + column] = sum;
    }
  return result;
}
// The plane on points x that `plane` gives on m x.
Plane pull_back(const Plane& plane, const Matrix& m) {
  Plane result{};
  for (int column = 0; column < 4; ++column)
    for (int k = 0; k < 4; ++k) result[column] += plane[k] * m[k * 4 + column];
  return result;
}
std::optional<Matrix> invert(const Matrix& m) {
  core::SpatialMatrix spatial;
  spatial.m = m;
  const auto inverse = core::inverse(spatial);
  if (!inverse) return std::nullopt;
  return inverse->m;
}
// A turn by `angle` around the axis whose plane holds `u` and `v` (u, v, axis right-handed):
// u turns towards v.
Matrix rotation(std::size_t u, std::size_t v, double angle) {
  const double c = std::cos(angle), s = std::sin(angle);
  auto result = kIdentity;
  result[u * 4 + u] = c;
  result[u * 4 + v] = -s;
  result[v * 4 + u] = s;
  result[v * 4 + v] = c;
  return result;
}
Matrix reflection(std::size_t axis) {
  auto result = kIdentity;
  result[axis * 5] = -1;
  return result;
}

// One copy in output space: its transform and the planes that keep its source points.
struct Copy final {
  Matrix transform{kIdentity};
  std::vector<Plane> planes;
};
// One operation of a Kaleidoscope stage in its object space.
struct Operation final {
  Matrix transform{kIdentity};
  std::vector<Plane> planes;
};
// The operations of one Kaleidoscope in object space: the mirrors in X, Y, Z order, then the
// radial copies around its Axis.
std::vector<Operation> operations(const core::Particle3DKaleidoscope& kaleidoscope) {
  std::vector<Operation> result{Operation{}};
  const auto compose = [&](const std::vector<Operation>& stage) {
    std::vector<Operation> next;
    next.reserve(result.size() * stage.size());
    for (const auto& before : result)
      for (const auto& step : stage) {
        Operation combined{multiply(step.transform, before.transform), before.planes};
        for (const auto& plane : step.planes) combined.planes.push_back(pull_back(plane, before.transform));
        next.push_back(std::move(combined));
      }
    result = std::move(next);
  };
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const auto mode = kaleidoscope.mirror[axis];
    if (mode == core::Particle3DKaleidoscopeMirror::off) continue;
    std::vector<Plane> kept;
    if (mode != core::Particle3DKaleidoscopeMirror::everything) {
      Plane plane{};
      plane[axis] = mode == core::Particle3DKaleidoscopeMirror::positive ? 1 : -1;
      kept.push_back(plane);
    }
    compose({Operation{kIdentity, kept}, Operation{reflection(axis), kept}});
  }
  if (kaleidoscope.radial != core::Particle3DKaleidoscopeRadial::off) {
    const auto sectors = std::max<std::uint32_t>(kaleidoscope.sectors, 2);
    const double step = 2 * std::numbers::pi / double(sectors);
    // The turning plane: u is the next axis after Axis in X, Y, Z order, v the one after it.
    const auto axis = std::size_t(kaleidoscope.axis);
    const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
    std::vector<Plane> wedge;
    // The source slice runs from u to the first step, turning towards v.
    if (kaleidoscope.radial == core::Particle3DKaleidoscopeRadial::wedge) {
      Plane start{}, end{};
      start[v] = 1;
      end[u] = std::sin(step);
      end[v] = -std::cos(step);
      wedge = {start, end};
    }
    std::vector<Operation> stage;
    for (std::uint32_t k = 0; k < sectors; ++k) {
      // Alternate Reflection: odd copies reflect the slice across u, then turn it one step
      // further, so neighbours meet as reflections (an odd count leaves one plain seam).
      if (kaleidoscope.alternate && (k & 1U) != 0)
        stage.push_back({multiply(rotation(u, v, double(k + 1) * step), reflection(v)), wedge});
      else
        stage.push_back({rotation(u, v, double(k) * step), wedge});
    }
    compose(stage);
  }
  return result;
}

// The chains of copies per population, built once per frame.
struct Chains final {
  std::vector<std::uint32_t> population_chain;  // ~0u: no Kaleidoscope.
  std::vector<std::vector<Copy>> chains;
  KaleidoscopePlan plan;
};
bool applies(const core::Particle3DKaleidoscope& kaleidoscope, std::size_t population) {
  return kaleidoscope.populations.empty() ||
         (population < kaleidoscope.populations.size() && kaleidoscope.populations[population] > 0);
}
Chains build_chains(const core::Particle3DFrame& frame) {
  Chains result;
  const auto populations = std::max<std::size_t>(frame.groups.size(), 1);
  // Each Kaleidoscope in output space, once.
  std::vector<std::vector<Operation>> placed;
  for (const auto& kaleidoscope : frame.kaleidoscopes) {
    const auto object = kaleidoscope.output_from_object.m;
    const auto inverse = invert(object);
    auto& output = placed.emplace_back();
    if (!inverse) continue;  // A zero-scale Kaleidoscope copies nothing.
    for (auto operation : operations(kaleidoscope)) {
      operation.transform = multiply(object, multiply(operation.transform, *inverse));
      for (auto& plane : operation.planes) plane = pull_back(plane, *inverse);
      output.push_back(std::move(operation));
    }
  }
  std::size_t skipped = 0;
  // The drawn copies (particle slots in use times copies) must fit the 24-bit rank field; the
  // draw checks that against the slots actually in use, not the system's Maximum.
  const std::uint64_t copy_limit = core::kParticle3DKaleidoscopeCopies;
  std::vector<std::vector<bool>> masks;
  result.population_chain.assign(populations, ~0U);
  for (std::size_t population = 0; population < populations; ++population) {
    std::vector<Copy> chain{Copy{}};
    std::vector<bool> mask(frame.kaleidoscopes.size(), false);
    for (std::size_t k = 0; k < frame.kaleidoscopes.size(); ++k) {
      if (!applies(frame.kaleidoscopes[k], population) || placed[k].empty()) continue;
      std::size_t planes = 0;
      for (const auto& copy : chain) planes = std::max(planes, copy.planes.size());
      std::size_t added = 0;
      for (const auto& operation : placed[k]) added = std::max(added, operation.planes.size());
      if (chain.size() * placed[k].size() > copy_limit || planes + added > core::kParticle3DKaleidoscopePlanes) {
        ++skipped;
        continue;
      }
      std::vector<Copy> next;
      next.reserve(chain.size() * placed[k].size());
      for (const auto& before : chain)
        for (const auto& operation : placed[k]) {
          Copy combined{multiply(operation.transform, before.transform), before.planes};
          for (const auto& plane : operation.planes) combined.planes.push_back(pull_back(plane, before.transform));
          next.push_back(std::move(combined));
        }
      chain = std::move(next);
      mask[k] = true;
    }
    if (chain.size() == 1 && chain.front().planes.empty()) continue;
    // Populations reached by the same Kaleidoscopes share one chain.
    const auto found = std::ranges::find(masks, mask);
    if (found != masks.end()) {
      result.population_chain[population] = std::uint32_t(found - masks.begin());
      continue;
    }
    result.population_chain[population] = std::uint32_t(result.chains.size());
    masks.push_back(mask);
    result.plan.copies = std::max(result.plan.copies, std::uint32_t(chain.size()));
    for (const auto& copy : chain) result.plan.clips |= !copy.planes.empty();
    result.chains.push_back(std::move(chain));
  }
  if (skipped)
    result.plan.diagnostic = "Kaleidoscope: " + std::to_string(skipped) +
        " stacked Kaleidoscope copies were left out: a particle can have at most " +
        std::to_string(copy_limit) + " copies and " + std::to_string(core::kParticle3DKaleidoscopePlanes) +
        " cutting planes. Reduce Sectors, mirrors, stacked Kaleidoscopes or the particle count.";
  return result;
}
std::uint32_t word(double value) { return std::bit_cast<std::uint32_t>(float(value)); }
}  // namespace

KaleidoscopePlan kaleidoscope_plan(const core::Particle3DFrame& frame) {
  if (frame.kaleidoscopes.empty() || frame.splats) return {};
  return build_chains(frame).plan;
}

std::uint32_t append_kaleidoscope_section(const core::Particle3DFrame& frame, std::vector<std::uint32_t>& table) {
  if (frame.kaleidoscopes.empty() || frame.splats) return 0;
  const auto chains = build_chains(frame);
  if (chains.chains.empty()) return 0;
  const auto section = std::uint32_t(table.size());
  const auto populations = std::uint32_t(chains.population_chain.size());
  table.insert(table.end(), {chains.plan.copies, chains.plan.clips ? 1U : 0U, std::uint32_t(chains.chains.size()), populations});
  table.insert(table.end(), chains.population_chain.begin(), chains.population_chain.end());
  const auto directory = table.size();
  table.resize(table.size() + 2 * chains.chains.size());
  // State spaces: world-space particles map through output_from_world, local ones through
  // output_from_local; a copy is the same output transform seen from each.
  const std::array<Matrix, 2> spaces{frame.output_from_world.m, frame.output_from_local.m};
  std::array<Matrix, 2> inverses{kIdentity, kIdentity};
  for (std::size_t s = 0; s < 2; ++s)
    if (const auto inverse = invert(spaces[s])) inverses[s] = *inverse;
  for (std::size_t c = 0; c < chains.chains.size(); ++c) {
    const auto& chain = chains.chains[c];
    table[directory + 2 * c] = std::uint32_t(table.size());
    table[directory + 2 * c + 1] = std::uint32_t(chain.size());
    for (const auto& copy : chain)
      for (std::size_t s = 0; s < 2; ++s) {
        const auto matrix = multiply(inverses[s], multiply(copy.transform, spaces[s]));
        for (int k = 0; k < 12; ++k) table.push_back(word(matrix[k]));
        // A reflection (negative determinant) flips camera-facing Sprites horizontally.
        const double determinant = matrix[0] * (matrix[5] * matrix[10] - matrix[6] * matrix[9]) -
                                   matrix[1] * (matrix[4] * matrix[10] - matrix[6] * matrix[8]) +
                                   matrix[2] * (matrix[4] * matrix[9] - matrix[5] * matrix[8]);
        table.insert(table.end(), {std::uint32_t(copy.planes.size()), determinant < 0 ? 1U : 0U, 0U, 0U});
        for (std::size_t p = 0; p < core::kParticle3DKaleidoscopePlanes; ++p) {
          Plane plane{0, 0, 0, 1};
          if (p < copy.planes.size()) {
            plane = pull_back(copy.planes[p], spaces[s]);
            const double length = std::hypot(plane[0], plane[1], plane[2]);
            if (length > 0)
              for (auto& value : plane) value /= length;
          }
          for (double value : plane) table.push_back(word(value));
        }
      }
  }
  return section;
}
}  // namespace vecto::renderer::particles3d
