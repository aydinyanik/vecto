#include "particles_3d_surface_rig.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {

std::uint32_t float_word(double value) { return std::bit_cast<std::uint32_t>(float(value)); }
float word_float(std::uint32_t word) { return std::bit_cast<float>(word); }

// The rig section's fields (particles_3d_surface_rig.hpp), as word indices after its start.
enum RigField : std::uint32_t {
  kVertexCount, kTriangleCount, kPaletteCount, kWeightCount, kPartsAt, kVerticesAt, kTrianglesAt, kBoxesAt,
  kPosedAt, kNearestAt, kNearestSpareAt, kCrossingsAt, kResolution, kPointLimit, kClosed, kPartCount,
};

// The most points a step's lattice holds at `resolution`: at most Resolution + 1 cells and the
// padding on every side, within the grid point limit.
std::uint32_t point_limit(std::uint32_t resolution) {
  const auto side = std::size_t(std::clamp<std::uint32_t>(resolution, 1, 4096)) + 2 + 2 * kParticleSurfacePadding;
  return std::uint32_t(std::min(side * side * side, kParticleSurfacePointLimit));
}

// The pose words' layout: palette and morph-weight counts, then both ends' palettes and weights.
struct PoseView final {
  std::span<const std::uint32_t> words;
  std::uint32_t palettes{}, weights{};
  [[nodiscard]] float matrix(unsigned which, std::uint32_t entry, unsigned index) const {
    return word_float(words[kParticleObjectPoseHeaderWords + (which * palettes + entry) * kParticleObjectPaletteWords + index]);
  }
  [[nodiscard]] float weight(unsigned which, std::uint32_t slot) const {
    return word_float(words[kParticleObjectPoseHeaderWords + 2 * palettes * kParticleObjectPaletteWords + which * weights + slot]);
  }
};

PoseView pose_view(std::span<const std::uint32_t> pose, std::uint32_t palettes, std::uint32_t weights) {
  if (pose.size() < kParticleObjectPoseHeaderWords || pose[0] != palettes || pose[1] != weights ||
      pose.size() != kParticleObjectPoseHeaderWords + 2 * (std::size_t(palettes) * kParticleObjectPaletteWords + weights))
    throw std::runtime_error("3D particle surface pose does not match its model.");
  return {pose, palettes, weights};
}

} // namespace

std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_posable_surface_grid(const Particle3DSurfaceRig& rig,
    std::uint32_t resolution, std::uint64_t digest) {
  const auto vertices = rig.rest.size();
  if (rig.triangles.empty() || vertices == 0 || rig.joints.size() != vertices || rig.skin.size() != vertices)
    return nullptr;
  std::vector<std::uint32_t> part_of(vertices, UINT32_MAX);
  std::size_t morph_words = 0;
  for (std::uint32_t p = 0; p < rig.parts.size(); ++p) {
    const auto& part = rig.parts[p];
    if (std::size_t(part.vertex_base) + part.vertex_count > vertices || part.palette_base >= rig.palettes)
      throw std::runtime_error("3D particle surface rig is malformed.");
    std::fill_n(part_of.begin() + part.vertex_base, part.vertex_count, p);
    morph_words += std::size_t(part.morph_count) * part.vertex_count * 3;
  }
  if (morph_words / 3 != rig.morphs.size()) throw std::runtime_error("3D particle surface rig is malformed.");
  for (const auto& triangle : rig.triangles)
    for (const auto index : triangle)
      if (index >= vertices || part_of[index] == UINT32_MAX) throw std::runtime_error("3D particle surface rig is malformed.");

  // Whether every piece is closed, read at rest: posing keeps which vertices an edge joins.
  Particle3DSurfaceMesh rest;
  rest.positions.reserve(vertices);
  for (const auto& position : rig.rest) rest.positions.push_back({position[0], position[1], position[2]});
  rest.triangles = rig.triangles;
  rest.pieces.reserve(rig.triangles.size());
  for (const auto& triangle : rig.triangles) rest.pieces.push_back(rig.parts[part_of[triangle[0]]].piece);
  const bool closed = particle_3d_surface_closed(rest);

  const auto limit = point_limit(resolution);
  const auto gap = 4 * std::size_t(limit) + kSurfacePosedVertexWords * vertices;
  const auto section = kParticleSurfaceHeaderWords + gap;
  const auto parts_at = section + kSurfaceRigWords;
  const auto vertices_at = parts_at + rig.parts.size() * kSurfaceRigPartWords;
  const auto morphs_at = vertices_at + vertices * kSurfaceRigVertexWords;
  const auto triangles_at = morphs_at + morph_words;
  const auto boxes_at = triangles_at + rig.triangles.size() * kSurfaceRigTriangleWords;
  const auto end = boxes_at + std::size_t(rig.palettes) * kSurfaceRigBoxWords;
  if (end > UINT32_MAX) throw std::runtime_error("3D particle surface mesh is too large.");

  auto grid = std::make_shared<Particle3DSurfaceGrid>();
  grid->digest = digest;
  grid->gap_at = std::uint32_t(kParticleSurfaceHeaderWords);
  grid->gap_words = std::uint32_t(gap);
  auto& words = grid->words;
  words.reserve(end - gap);
  words.resize(kParticleSurfaceHeaderWords, 0);
  words[7] = closed ? 1U : 0U;
  words[14] = std::uint32_t(section);
  words[15] = limit;
  const auto posed_at = kParticleSurfaceHeaderWords + 4 * std::size_t(limit);
  for (const std::size_t value : {vertices, rig.triangles.size(), std::size_t(rig.palettes), std::size_t(rig.weights),
           parts_at, vertices_at, triangles_at, boxes_at, posed_at, kParticleSurfaceHeaderWords + std::size_t(limit),
           kParticleSurfaceHeaderWords + 2 * std::size_t(limit), kParticleSurfaceHeaderWords + 3 * std::size_t(limit),
           std::size_t(resolution), std::size_t(limit), std::size_t(closed ? 1 : 0), rig.parts.size()})
    words.push_back(std::uint32_t(value));
  std::size_t morph_offset = morphs_at;
  for (const auto& part : rig.parts) {
    words.insert(words.end(), {part.palette_base, part.skinned ? 1U : 0U, std::uint32_t(morph_offset), part.morph_count,
                                  part.weight_base, part.vertex_base, part.vertex_count, part.piece});
    morph_offset += std::size_t(part.morph_count) * part.vertex_count * 3;
  }
  for (std::size_t v = 0; v < vertices; ++v) {
    for (const float value : rig.rest[v]) words.push_back(std::bit_cast<std::uint32_t>(value));
    words.push_back(part_of[v]);
    const auto& joints = rig.joints[v];
    words.push_back(std::uint32_t(joints[0]) | std::uint32_t(joints[1]) << 16);
    words.push_back(std::uint32_t(joints[2]) | std::uint32_t(joints[3]) << 16);
    for (const float value : rig.skin[v]) words.push_back(std::bit_cast<std::uint32_t>(value));
  }
  for (const auto& delta : rig.morphs)
    for (const float value : delta) words.push_back(std::bit_cast<std::uint32_t>(value));
  for (const auto& triangle : rig.triangles) {
    words.insert(words.end(), triangle.begin(), triangle.end());
    words.push_back(rig.parts[part_of[triangle[0]]].piece);
  }

  // Palette boxes: each vertex, widened by its morph deltas, in the box of every entry posing it.
  constexpr float kHuge = std::numeric_limits<float>::max();
  std::vector<std::array<float, 6>> boxes(rig.palettes, {kHuge, kHuge, kHuge, -kHuge, -kHuge, -kHuge});
  std::size_t morph_base = 0;
  for (const auto& part : rig.parts) {
    for (std::uint32_t v = 0; v < part.vertex_count; ++v) {
      const auto index = part.vertex_base + v;
      std::array<float, 3> reach{};
      for (std::uint32_t m = 0; m < part.morph_count; ++m) {
        const auto& delta = rig.morphs[morph_base + std::size_t(m) * part.vertex_count + v];
        for (unsigned axis = 0; axis < 3; ++axis) reach[axis] += std::abs(delta[axis]);
      }
      const auto widen = [&](std::uint32_t entry) {
        if (entry >= rig.palettes) throw std::runtime_error("3D particle surface rig is malformed.");
        auto& box = boxes[entry];
        for (unsigned axis = 0; axis < 3; ++axis) {
          box[axis] = std::min(box[axis], rig.rest[index][axis] - reach[axis]);
          box[3 + axis] = std::max(box[3 + axis], rig.rest[index][axis] + reach[axis]);
        }
      };
      if (!part.skinned) {
        widen(part.palette_base);
        continue;
      }
      for (unsigned j = 0; j < 4; ++j)
        if (rig.skin[index][j] != 0) widen(part.palette_base + rig.joints[index][j]);
    }
    morph_base += std::size_t(part.morph_count) * part.vertex_count;
  }
  for (const auto& box : boxes)
    for (const float value : box) words.push_back(std::bit_cast<std::uint32_t>(value));
  return grid;
}

std::shared_ptr<const Particle3DSurfacePose> particle_3d_surface_pose(const Particle3DSurfaceGrid& grid,
    std::span<const std::uint32_t> pose) {
  const auto& words = grid.words;
  if (grid.gap_at != kParticleSurfaceHeaderWords || words.size() < kParticleSurfaceHeaderWords + kSurfaceRigWords)
    throw std::runtime_error("3D particle surface grid is not posable.");
  // Rig offsets count the GPU-only words; the CPU copy has none.
  const auto at = [&](std::size_t offset) { return offset - grid.gap_words; };
  const auto section = at(words[14]);
  const auto palettes = words[section + kPaletteCount], weights = words[section + kWeightCount];
  const auto view = pose_view(pose, palettes, weights);
  const auto resolution = words[section + kResolution], limit = words[section + kPointLimit];
  const auto boxes = at(words[section + kBoxesAt]);

  // The start pose's conservative bounds: a vertex blended from several entries lies within the
  // posed boxes of those entries.
  std::array<double, 3> low{}, high{};
  bool any = false;
  for (std::uint32_t entry = 0; entry < palettes; ++entry) {
    std::array<float, 6> box{};
    for (unsigned i = 0; i < 6; ++i) box[i] = word_float(words[boxes + std::size_t(entry) * kSurfaceRigBoxWords + i]);
    if (box[0] > box[3]) continue;
    for (unsigned corner = 0; corner < 8; ++corner) {
      const std::array<double, 3> point{box[(corner & 1) ? 3 : 0], box[(corner & 2) ? 4 : 1], box[(corner & 4) ? 5 : 2]};
      for (unsigned row = 0; row < 3; ++row) {
        const double value = view.matrix(0, entry, 4 * row) * point[0] + view.matrix(0, entry, 4 * row + 1) * point[1] +
            view.matrix(0, entry, 4 * row + 2) * point[2] + view.matrix(0, entry, 4 * row + 3);
        low[row] = any ? std::min(low[row], value) : value;
        high[row] = any ? std::max(high[row], value) : value;
      }
      any = true;
    }
  }
  if (!any) return nullptr;
  const double longest = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
  if (!(longest > 0) || !std::isfinite(longest)) return nullptr;

  // The lattice of a baked grid around those bounds, within the grid's point limit.
  double cell = longest / double(std::clamp<std::uint32_t>(resolution, 1, 4096));
  std::array<std::uint32_t, 3> size{};
  const auto measure = [&] {
    std::size_t points = 1;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      size[axis] = std::uint32_t(std::ceil((high[axis] - low[axis]) / cell)) + 1 + 2 * kParticleSurfacePadding;
      points *= size[axis];
    }
    return points;
  };
  for (auto points = measure(); points > limit; points = measure())
    cell *= std::max(std::cbrt(double(points) / double(limit)), 1.01);

  auto result = std::make_shared<Particle3DSurfacePose>();
  auto& out = result->words;
  out.reserve(kParticleSurfacePoseHeaderWords + pose.size());
  out.insert(out.end(), size.begin(), size.end());
  out.push_back(float_word(cell));
  for (std::size_t axis = 0; axis < 3; ++axis)
    out.push_back(float_word(.5 * (low[axis] + high[axis]) - .5 * cell * double(size[axis] - 1)));
  out.push_back(words[section + kClosed]);
  for (const double value : low) out.push_back(float_word(value));
  for (const double value : high) out.push_back(float_word(value));
  out.insert(out.end(), pose.begin(), pose.end());
  return result;
}

Particle3DSurfaceMesh particle_3d_posed_rig_mesh(const Particle3DSurfaceRig& rig, std::span<const std::uint32_t> pose,
    unsigned which) {
  const auto view = pose_view(pose, rig.palettes, rig.weights);
  Particle3DSurfaceMesh mesh;
  mesh.positions.resize(rig.rest.size());
  std::size_t morph_base = 0;
  for (const auto& part : rig.parts) {
    for (std::uint32_t v = 0; v < part.vertex_count; ++v) {
      const auto index = part.vertex_base + v;
      std::array<float, 3> point = rig.rest[index];
      for (std::uint32_t m = 0; m < part.morph_count; ++m) {
        const auto& delta = rig.morphs[morph_base + std::size_t(m) * part.vertex_count + v];
        const float weight = view.weight(which, part.weight_base + m);
        for (unsigned axis = 0; axis < 3; ++axis) point[axis] += weight * delta[axis];
      }
      std::array<float, 12> rows{};
      if (!part.skinned) {
        for (unsigned i = 0; i < 12; ++i) rows[i] = view.matrix(which, part.palette_base, i);
      } else {
        for (unsigned j = 0; j < 4; ++j) {
          const float weight = rig.skin[index][j];
          if (weight == 0) continue;
          for (unsigned i = 0; i < 12; ++i) rows[i] += weight * view.matrix(which, part.palette_base + rig.joints[index][j], i);
        }
      }
      for (unsigned row = 0; row < 3; ++row)
        mesh.positions[index][row] = rows[4 * row] * point[0] + rows[4 * row + 1] * point[1] + rows[4 * row + 2] * point[2] +
            rows[4 * row + 3];
    }
    morph_base += std::size_t(part.morph_count) * part.vertex_count;
  }
  std::vector<std::uint32_t> part_of(rig.rest.size(), 0);
  for (std::uint32_t p = 0; p < rig.parts.size(); ++p)
    std::fill_n(part_of.begin() + rig.parts[p].vertex_base, rig.parts[p].vertex_count, p);
  mesh.triangles = rig.triangles;
  mesh.pieces.reserve(rig.triangles.size());
  for (const auto& triangle : rig.triangles) mesh.pieces.push_back(rig.parts[part_of[triangle[0]]].piece);
  return mesh;
}

} // namespace vecto::core
