#include "instance_batch_scene.hpp"
#include "ray_camera_view.hpp"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>

namespace vecto::solid {
namespace {
using Affine = std::array<double, 12>;  // Row-major 3x4.

Affine affine(const core::SpatialMatrix& matrix) {
  Affine result;
  std::copy_n(matrix.m.begin(), 12, result.begin());
  return result;
}

// a after b, for both row-major 3x4 with any scalar type.
template <class A, class B>
Affine compose(const A& a, const B& b) {
  Affine result;
  for (unsigned row = 0; row < 3; ++row) {
    const double x = a[row * 4], y = a[row * 4 + 1], z = a[row * 4 + 2];
    for (unsigned column = 0; column < 4; ++column)
      result[row * 4 + column] = x * b[column] + y * b[4 + column] + z * b[8 + column];
    result[row * 4 + 3] += a[row * 4 + 3];
  }
  return result;
}

// The length a matrix stretches a unit vector to at most (its Frobenius norm).
template <class Matrix>
double stretch(const Matrix& m) {
  double sum = 0;
  for (const unsigned n : {0u, 1u, 2u, 4u, 5u, 6u, 8u, 9u, 10u}) sum += double(m[n]) * double(m[n]);
  return std::sqrt(sum);
}

// A bijection of 64-bit values (the SplitMix64 finalizer): distinct inputs stay distinct.
std::uint64_t mixed(std::uint64_t value) {
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
  return value ^ (value >> 31);
}

std::optional<UnitShape> measure(std::span<const BatchPiece> pieces) {
  constexpr double infinity = std::numeric_limits<double>::infinity();
  double low[3]{infinity, infinity, infinity}, high[3]{-infinity, -infinity, -infinity};
  for (const auto& piece : pieces) {
    const auto& m = piece.placement.m;
    for (const auto vertex : piece.mesh->vertices) {
      for (unsigned axis = 0; axis < 3; ++axis) {
        const double value = m[axis * 4] * vertex.x + m[axis * 4 + 1] * vertex.y + m[axis * 4 + 2] * vertex.z +
            m[axis * 4 + 3];
        low[axis] = std::min(low[axis], value);
        high[axis] = std::max(high[axis], value);
      }
    }
  }
  const double longest = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
  // Also false for an empty or non-finite box: its copies would have no size to scale.
  if (!(longest > 0) || !std::isfinite(longest)) return std::nullopt;
  const double scale = 1 / longest;
  double half_diagonal = 0;
  Affine unit_from_shape{};
  for (unsigned axis = 0; axis < 3; ++axis) {
    unit_from_shape[axis * 5] = scale;
    unit_from_shape[axis * 4 + 3] = -scale * (low[axis] + high[axis]) / 2;
    const double half = scale * (high[axis] - low[axis]) / 2;
    half_diagonal += half * half;
  }
  UnitShape shape;
  shape.radius = std::sqrt(half_diagonal);
  shape.unit_from_mesh.reserve(pieces.size());
  for (const auto& piece : pieces) {
    shape.unit_from_mesh.push_back(compose(unit_from_shape, affine(piece.placement)));
    // A displaced surface leaves the box of its vertices by at most its reach.
    shape.radius = std::max(shape.radius,
        std::sqrt(half_diagonal) + double(piece.reach) * stretch(shape.unit_from_mesh.back()));
  }
  if (!std::isfinite(shape.radius)) return std::nullopt;
  return shape;
}
}

void UnitShapeCache::begin() noexcept {
  for (auto& entry : entries_) entry.used = false;
}

std::shared_ptr<const UnitShape> UnitShapeCache::find(std::span<const BatchPiece> pieces) {
  const auto same = [&](const Entry& entry) {
    if (entry.meshes.size() != pieces.size()) return false;
    for (std::size_t n = 0; n < pieces.size(); ++n)
      if (entry.meshes[n] != pieces[n].mesh || !(entry.placements[n] == pieces[n].placement) ||
          entry.reaches[n] != pieces[n].reach)
        return false;
    return true;
  };
  if (const auto found = std::ranges::find_if(entries_, same); found != entries_.end()) {
    found->used = true;
    return found->shape;
  }
  Entry entry;
  for (const auto& piece : pieces) {
    entry.meshes.push_back(piece.mesh);
    entry.placements.push_back(piece.placement);
    entry.reaches.push_back(piece.reach);
  }
  if (auto shape = measure(pieces)) entry.shape = std::make_shared<const UnitShape>(std::move(*shape));
  entry.used = true;
  entries_.push_back(std::move(entry));
  return entries_.back().shape;
}

void UnitShapeCache::finish() {
  std::erase_if(entries_, [](const Entry& entry) { return !entry.used; });
}

std::size_t batch_instance_count(const SolidInstanceBatch& batch, std::span<const BatchShape> shapes) noexcept {
  std::size_t count = 0;
  for (const auto& particle : batch.instances)
    if (particle.shape < shapes.size() && shapes[particle.shape].unit) count += shapes[particle.shape].pieces.size();
  return count;
}

BatchBounds append_batch_instances(std::vector<Instance>& instances, const SolidInstanceBatch& batch,
    std::span<const BatchShape> shapes, const Instance& participant, std::uint64_t identity,
    std::vector<core::shader::field::FieldParticle>& particles) {
  const auto world_from_batch = affine(core::compose(world_from_artboard(), batch.placement));
  const std::uint64_t batch_identity = mixed(identity);
  constexpr double infinity = std::numeric_limits<double>::infinity();
  double low[3]{infinity, infinity, infinity}, high[3]{-infinity, -infinity, -infinity};
  bool any = false;
  Instance instance = participant;
  instance.participant_shared = true;
  for (const auto& particle : batch.instances) {
    if (particle.shape >= shapes.size()) continue;
    const auto& shape = shapes[particle.shape];
    if (!shape.unit || shape.pieces.empty()) continue;
    const auto& placement = particle.placement;
    float sum = particle.tint[0] + particle.tint[1] + particle.tint[2] + particle.opacity;
    for (const float value : placement) sum += value;
    // One test for all sixteen numbers: a sum is finite only if every term is.
    if (!std::isfinite(sum) || !(particle.opacity > 0)) continue;
    const auto world_from_unit = compose(world_from_batch, placement);
    // A particle's pieces share its identity hash: its own coverage seed, and with the piece
    // index its source identities.
    const std::uint64_t particle_identity = mixed(particle.identity ^ batch_identity);
    instance.primary_seed = std::uint32_t(particle_identity ^ (particle_identity >> 32));
    if (!instance.primary_seed) instance.primary_seed = 1;
    instance.tint = {std::max(particle.tint[0], 0.f), std::max(particle.tint[1], 0.f), std::max(particle.tint[2], 0.f)};
    instance.opacity = std::min(particle.opacity, 1.f);
    instance.particle = ~0u;
    if (particle.particle) {
      // World as programs read it (program_point / program_direction): metres to document pixels,
      // Y and Z flipped.
      core::shader::field::FieldParticle state;
      const double centre[3]{world_from_unit[3], world_from_unit[7], world_from_unit[11]};
      const double sign[3]{100, -100, -100};
      for (unsigned row = 0; row < 3; ++row) {
        double v = 0;
        for (unsigned k = 0; k < 3; ++k) v += world_from_batch[row * 4 + k] * particle.velocity[k];
        state.position[row] = float(centre[row] * sign[row]);
        state.velocity[row] = float(v * sign[row]);
      }
      state.age = particle.age;
      state.lifetime = particle.lifetime;
      state.low = particle.low;
      state.high = particle.high;
      instance.particle = std::uint32_t(particles.size());
      particles.push_back(state);
    }
    bool traced = false;
    for (std::size_t n = 0; n < shape.pieces.size(); ++n) {
      const auto world_from_mesh = compose(world_from_unit, shape.unit->unit_from_mesh[n]);
      float total = 0;
      for (unsigned index = 0; index < 12; ++index) {
        instance.world_from_local.values[index] = float(world_from_mesh[index]);
        total += instance.world_from_local.values[index];
      }
      // What scene validation would refuse must not fail the frame here.
      if (!std::isfinite(total) || !invertible_transform(instance.world_from_local)) continue;
      const auto& piece = shape.pieces[n];
      const std::uint64_t source = mixed(particle_identity + n);
      instance.source_id = source ? source : 1;
      instance.mesh = piece.mesh_index;
      instance.material = piece.material;
      instance.receive_shadows = piece.receive_shadows;
      instance.visibility_mask = piece.visibility_mask;
      instance.hidden_rays = piece.hidden_rays;
      instances.push_back(instance);
      traced = true;
    }
    if (!traced) continue;
    // Every point of the unit shape lies within its radius of the origin, so a copy lies
    // within the placement's stretch of that radius around the placement's translation.
    const double reach = stretch(placement) * shape.unit->radius;
    for (unsigned axis = 0; axis < 3; ++axis) {
      const double centre = placement[axis * 4 + 3];
      low[axis] = std::min(low[axis], centre - reach);
      high[axis] = std::max(high[axis], centre + reach);
    }
    any = true;
  }
  if (!any) return {};
  // Rounded outward: the box stays conservative in single precision.
  const auto below = [](double value) { return std::nextafter(float(value), -std::numeric_limits<float>::infinity()); };
  const auto above = [](double value) { return std::nextafter(float(value), std::numeric_limits<float>::infinity()); };
  return {{below(low[0]), below(low[1]), below(low[2])}, {above(high[0]), above(high[1]), above(high[2])}, true};
}

bool has_batch_instances(const SolidFrameInput& input) noexcept {
  return std::ranges::any_of(input.instance_batches,
      [](const auto& batch) { return batch && !batch->instances.empty(); });
}
}
