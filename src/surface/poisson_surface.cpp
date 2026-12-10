// Screened Poisson surface reconstruction (Point Cloud > Mesh; gaussian-splats.md section 12) on
// the pinned PoissonRecon headers (tools/setup_poisson.py). The solver closes its surface across
// space nothing was measured in, so the reconstructed vertices are kept only near the samples.
#include "vecto/core/surface_reconstruction.hpp"

#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

// The library ends the process on an internal error and writes warnings to the console; inside
// the application an error is a failed job and warnings are not shown.
#define MK_ERROR_OUT(...) throw std::runtime_error("The surface solver failed")
#define MK_WARN(...) static_cast<void>(0)
#define MK_WARN_ONCE(...) static_cast<void>(0)
#include "PreProcessor.h"
#include "Reconstructors.h"

namespace vecto::core {
namespace {

using Real = float;
constexpr unsigned kDimension = 3;
constexpr unsigned kMinimumDepth = 5;
constexpr unsigned kMaximumDepth = 12;
constexpr std::size_t kMinimumSamples = 100;
// The library fits the samples into a cube this much larger than their bounds.
constexpr double kCubeScale = 1.1;
// Triangles the extraction draws per cell the samples occupy, at a level whose cells are several
// sample spacings wide (measured 1.6; the margin covers surfaces the solver closes between samples).
constexpr double kTrianglesPerCell = 1.7;
// The finest cell, in sample spacings: about two triangles per sample.
constexpr double kCellSpacings = 1.25;
// The share of the triangle and vertex limits a mesh is planned to use; the rest covers the estimate.
constexpr double kPlannedShare = 0.8;

// A colour the solver carries from the samples to the vertices.
struct Color final {
  Real r{}, g{}, b{};

  Color& operator+=(const Color& other) {
    r += other.r;
    g += other.g;
    b += other.b;
    return *this;
  }
  Color& operator*=(Real scale) {
    r *= scale;
    g *= scale;
    b *= scale;
    return *this;
  }
  Color& operator/=(Real scale) { return operator*=(1 / scale); }
  Color operator+(const Color& other) const { return {r + other.r, g + other.g, b + other.b}; }
  Color operator*(Real scale) const { return {r * scale, g * scale, b * scale}; }
  Color operator/(Real scale) const { return operator*(1 / scale); }
};

void add_atomically(volatile Real& target, Real value) {
  std::atomic_ref<Real>(const_cast<Real&>(target)).fetch_add(value, std::memory_order_relaxed);
}

}  // namespace
}  // namespace vecto::core

namespace PoissonRecon {
template <>
struct Atomic<vecto::core::Color> {
  static void Add(volatile vecto::core::Color& a, const vecto::core::Color& b) {
    vecto::core::add_atomically(a.r, b.r);
    vecto::core::add_atomically(a.g, b.g);
    vecto::core::add_atomically(a.b, b.b);
  }
};
}  // namespace PoissonRecon

namespace vecto::core {
namespace {

using Position = PoissonRecon::Point<Real, kDimension>;

// The samples as the solver reads them. A requested stop ends the stream early: the solver then
// finishes quickly on what it read and the caller discards the result.
class SampleStream final : public PoissonRecon::Reconstructor::InputOrientedSampleStream<Real, kDimension, Color> {
 public:
  SampleStream(std::span<const SurfaceSample> samples, std::stop_token stop) : samples_(samples), stop_(std::move(stop)) {}

  void reset() override { next_ = 0; }

  bool read(Position& position, Position& normal, Color& color) override {
    if (next_ >= samples_.size()) return false;
    if ((next_ & 0xFFFF) == 0 && stop_.stop_requested()) return false;
    const auto& sample = samples_[next_++];
    for (unsigned axis = 0; axis < kDimension; ++axis) {
      position[axis] = sample.position[axis];
      normal[axis] = sample.normal[axis];
    }
    color = {sample.color[0], sample.color[1], sample.color[2]};
    return true;
  }

 private:
  std::span<const SurfaceSample> samples_;
  std::stop_token stop_;
  std::size_t next_{};
};

struct RawMesh final {
  std::vector<float> positions, gradients, colors;
  std::vector<std::uint32_t> triangles;
};

class VertexStream final : public PoissonRecon::Reconstructor::OutputLevelSetVertexStream<Real, kDimension, Color> {
 public:
  explicit VertexStream(RawMesh& mesh) : mesh_(mesh) {}

  size_t size() const override { return mesh_.positions.size() / 3; }

  size_t write(const Position& position, const Position& gradient, const Real&, const Color& color) override {
    for (unsigned axis = 0; axis < kDimension; ++axis) {
      mesh_.positions.push_back(position[axis]);
      mesh_.gradients.push_back(gradient[axis]);
    }
    mesh_.colors.push_back(std::clamp(color.r, Real(0), Real(1)));
    mesh_.colors.push_back(std::clamp(color.g, Real(0), Real(1)));
    mesh_.colors.push_back(std::clamp(color.b, Real(0), Real(1)));
    return mesh_.positions.size() / 3 - 1;
  }

 private:
  RawMesh& mesh_;
};

class FaceStream final : public PoissonRecon::Reconstructor::OutputFaceStream<kDimension - 1> {
 public:
  explicit FaceStream(RawMesh& mesh) : mesh_(mesh) {}

  size_t size() const override { return mesh_.triangles.size() / 3; }

  size_t write(const std::vector<PoissonRecon::node_index_type>& polygon) override {
    // The extraction is asked for triangles; a longer polygon is fanned.
    for (std::size_t corner = 2; corner < polygon.size(); ++corner) {
      mesh_.triangles.push_back(static_cast<std::uint32_t>(polygon[0]));
      mesh_.triangles.push_back(static_cast<std::uint32_t>(polygon[corner - 1]));
      mesh_.triangles.push_back(static_cast<std::uint32_t>(polygon[corner]));
    }
    return mesh_.triangles.size() / 3 - 1;
  }

 private:
  RawMesh& mesh_;
};

struct Cube final {
  std::array<double, 3> low{};
  double side{};
};

Cube solver_cube(std::span<const SurfaceSample> samples) {
  std::array<double, 3> low{}, high{};
  low.fill(std::numeric_limits<double>::infinity());
  high.fill(-std::numeric_limits<double>::infinity());
  for (const auto& sample : samples) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
      low[axis] = std::min(low[axis], double(sample.position[axis]));
      high[axis] = std::max(high[axis], double(sample.position[axis]));
    }
  }
  Cube cube;
  for (std::size_t axis = 0; axis < 3; ++axis) cube.side = std::max(cube.side, high[axis] - low[axis]);
  cube.side *= kCubeScale;
  for (std::size_t axis = 0; axis < 3; ++axis) cube.low[axis] = 0.5 * (low[axis] + high[axis]) - 0.5 * cube.side;
  return cube;
}

float median_spacing(std::span<const SurfaceSample> samples) {
  std::vector<float> spacings;
  spacings.reserve(samples.size());
  for (const auto& sample : samples) {
    if (sample.spacing > 0 && std::isfinite(sample.spacing)) spacings.push_back(sample.spacing);
  }
  if (spacings.empty()) return 0;
  const auto middle = spacings.begin() + std::ptrdiff_t(spacings.size() / 2);
  std::nth_element(spacings.begin(), middle, spacings.end());
  return *middle;
}

// How finely a reconstruction is solved: the octree depth and how much larger than the samples'
// bounds the solver's cube is. A cell is the cube's side / 2^depth, so a wider cube at one depth
// gives every cell size between two depths.
struct Resolution final {
  unsigned depth{};
  double scale{kCubeScale};
};

// The finest cells that are not finer than the samples and whose surface fits the triangle and
// vertex limits. A surface crosses four times as many cells at each deeper level, so the cells
// the samples occupy at a coarse level, where measurement noise stays inside one cell, predict
// the triangles of every deeper one. The wanted cell size rarely is the plain cube's side over a
// power of two: the next deeper level is solved in a cube widened until its cells have that size.
Resolution choose_resolution(std::span<const SurfaceSample> samples, const Cube& cube, float spacing,
    const SurfaceReconstructionSettings& settings) {
  // Levels as real numbers: level L has cells of the plain cube's side / 2^L.
  // Cells of about the sample spacing: finer ones hold no sample of their own.
  const double finest = spacing > 0 ? std::clamp(std::log2(cube.side / (kCellSpacings * double(spacing))),
                                                 double(kMinimumDepth), double(kMaximumDepth))
                                    : double(kMaximumDepth);
  unsigned reference = kMinimumDepth + 1;
  if (spacing > 0) {
    const double coarse = std::floor(std::log2(cube.side / (4 * double(spacing))));
    reference = static_cast<unsigned>(std::clamp(coarse, double(kMinimumDepth), std::floor(finest)));
  }

  // The cells the samples occupy at the reference level, twelve bits per axis.
  const double cells = double(1u << reference);
  std::vector<std::uint64_t> keys(samples.size());
  for (std::size_t i = 0; i < samples.size(); ++i) {
    std::uint64_t key{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const double unit = (double(samples[i].position[axis]) - cube.low[axis]) / cube.side;
      const auto cell = static_cast<std::uint64_t>(std::clamp(unit * cells, 0., cells - 1));
      key = (key << kMaximumDepth) | cell;
    }
    keys[i] = key;
  }
  std::sort(keys.begin(), keys.end());
  const auto occupied = static_cast<double>(std::unique(keys.begin(), keys.end()) - keys.begin());

  // The level whose surface would use the planned share of the limits, and the finer of the two bounds.
  const double limit = kPlannedShare * std::min(double(settings.max_triangles), 2 * double(settings.max_vertices));
  const double affordable = double(reference) + 0.5 * std::log2(limit / (kTrianglesPerCell * occupied));
  const double planned = std::clamp(std::min(finest, affordable), double(kMinimumDepth), double(kMaximumDepth));

  Resolution resolution;
  resolution.depth = static_cast<unsigned>(std::ceil(planned));
  resolution.scale = kCubeScale * std::exp2(double(resolution.depth) - planned);
  return resolution;
}

// Where the samples support a surface: per power-of-two cell size, the cells that hold a sample
// whose reach (support x spacing) that size covers. A vertex is supported when a cell around it
// at any size holds such a sample, so it lies within one to two reaches of it.
class Support final {
 public:
  Support(std::span<const SurfaceSample> samples, const Cube& cube, float fallback_spacing, float support) : cube_(cube) {
    // Cell indices keep 21 bits per axis.
    const int coarsest_allowed = static_cast<int>(std::ceil(std::log2(cube.side / double(1 << 19))));
    std::map<int, std::vector<std::uint64_t>> levels;
    for (const auto& sample : samples) {
      const float spacing = sample.spacing > 0 && std::isfinite(sample.spacing) ? sample.spacing : fallback_spacing;
      const double reach = double(support) * double(spacing);
      if (!(reach > 0)) continue;
      const int exponent = std::max(coarsest_allowed, static_cast<int>(std::ceil(std::log2(reach))));
      levels[exponent].push_back(key(sample.position, std::ldexp(1., exponent), 0, 0, 0));
    }
    for (auto& [exponent, keys] : levels) {
      std::sort(keys.begin(), keys.end());
      keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
      levels_.push_back({std::ldexp(1., exponent), std::move(keys)});
    }
  }

  [[nodiscard]] bool empty() const noexcept { return levels_.empty(); }

  [[nodiscard]] bool covers(const float* position) const {
    const std::array<float, 3> point{position[0], position[1], position[2]};
    for (const auto& level : levels_) {
      for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            if (std::binary_search(level.keys.begin(), level.keys.end(), key(point, level.cell, dx, dy, dz))) return true;
          }
        }
      }
    }
    return false;
  }

 private:
  struct Level final {
    double cell{};
    std::vector<std::uint64_t> keys;
  };

  [[nodiscard]] std::uint64_t key(const std::array<float, 3>& position, double cell, int dx, int dy, int dz) const {
    const std::array<int, 3> offset{dx, dy, dz};
    std::uint64_t result{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const auto index = static_cast<std::int64_t>(std::floor((double(position[axis]) - cube_.low[axis]) / cell)) +
                         offset[axis] + (std::int64_t(1) << 20);
      result = (result << 21) | (static_cast<std::uint64_t>(index) & 0x1FFFFF);
    }
    return result;
  }

  Cube cube_;
  std::vector<Level> levels_;
};

RawMesh solve(std::span<const SurfaceSample> samples, const Resolution& resolution, const std::stop_token& stop,
    const std::function<void(float)>& report) {
  using namespace PoissonRecon;
  using Signatures = IsotropicUIntPack<kDimension,
      FEMDegreeAndBType<Reconstructor::Poisson::DefaultFEMDegree, Reconstructor::Poisson::DefaultFEMBoundary>::Signature>;
  using Solver = Reconstructor::Poisson::Solver<Real, kDimension, Signatures, Color>;
  using Implicit = Reconstructor::Implicit<Real, kDimension, Signatures, Color>;

  Reconstructor::Poisson::SolutionParameters<Real> parameters;
  parameters.depth = resolution.depth;
  parameters.scale = Real(resolution.scale);
  parameters.verbose = false;

  SampleStream stream(samples, stop);
  std::unique_ptr<Implicit> implicit(Solver::Solve(stream, parameters, Color()));
  if (stop.stop_requested()) throw SurfaceReconstructionStopped{};
  if (report) report(0.75f);

  Reconstructor::LevelSetExtractionParameters extraction;
  extraction.outputGradients = true;
  extraction.forceManifold = true;
  extraction.polygonMesh = false;
  extraction.verbose = false;

  RawMesh mesh;
  VertexStream vertices(mesh);
  FaceStream faces(mesh);
  implicit->extractLevelSet(vertices, faces, extraction);
  if (stop.stop_requested()) throw SurfaceReconstructionStopped{};
  if (report) report(0.9f);
  return mesh;
}

// Drops what the samples do not support, turns every triangle to face the side its samples were
// seen from, and gives every vertex its unit normal.
SurfaceMesh finish(const RawMesh& raw, const Support& support, unsigned depth) {
  const std::size_t vertex_count = raw.positions.size() / 3;
  std::vector<std::uint8_t> kept(vertex_count, 1);
  if (!support.empty()) {
    constexpr std::size_t kBlock = 4096;
    parallel_work((vertex_count + kBlock - 1) / kBlock, vertex_count * 256, [&](std::size_t block) {
      const std::size_t end = std::min(vertex_count, (block + 1) * kBlock);
      for (std::size_t vertex = block * kBlock; vertex < end; ++vertex) {
        kept[vertex] = support.covers(raw.positions.data() + vertex * 3) ? 1 : 0;
      }
    });
  }

  constexpr std::uint32_t kUnused = std::numeric_limits<std::uint32_t>::max();
  std::vector<std::uint32_t> remap(vertex_count, kUnused);
  SurfaceMesh mesh;
  mesh.depth = depth;
  const auto vertex = [&](std::uint32_t index) {
    if (remap[index] != kUnused) return remap[index];
    remap[index] = static_cast<std::uint32_t>(mesh.positions.size() / 3);
    const float* gradient = raw.gradients.data() + std::size_t(index) * 3;
    const float length = std::sqrt(gradient[0] * gradient[0] + gradient[1] * gradient[1] + gradient[2] * gradient[2]);
    for (std::size_t axis = 0; axis < 3; ++axis) {
      mesh.positions.push_back(raw.positions[std::size_t(index) * 3 + axis]);
      mesh.colors.push_back(raw.colors[std::size_t(index) * 3 + axis]);
      // The solved function falls along the sample normals: the surface normal is its downhill direction.
      mesh.normals.push_back(length > 0 ? -gradient[axis] / length : (axis == 2 ? 1.f : 0.f));
    }
    return remap[index];
  };

  for (std::size_t triangle = 0; triangle + 2 < raw.triangles.size(); triangle += 3) {
    const std::uint32_t a = raw.triangles[triangle], b = raw.triangles[triangle + 1], c = raw.triangles[triangle + 2];
    if (a >= vertex_count || b >= vertex_count || c >= vertex_count) continue;
    if (!kept[a] || !kept[b] || !kept[c]) continue;
    const std::uint32_t corners[3]{vertex(a), vertex(b), vertex(c)};

    // Counter-clockwise seen from the side the normals point to.
    const float* p0 = mesh.positions.data() + std::size_t(corners[0]) * 3;
    const float* p1 = mesh.positions.data() + std::size_t(corners[1]) * 3;
    const float* p2 = mesh.positions.data() + std::size_t(corners[2]) * 3;
    const float e1[3]{p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
    const float e2[3]{p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
    const float face[3]{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    float agreement{};
    for (const std::uint32_t corner : corners) {
      const float* normal = mesh.normals.data() + std::size_t(corner) * 3;
      agreement += face[0] * normal[0] + face[1] * normal[1] + face[2] * normal[2];
    }
    mesh.triangles.push_back(corners[0]);
    mesh.triangles.push_back(agreement < 0 ? corners[2] : corners[1]);
    mesh.triangles.push_back(agreement < 0 ? corners[1] : corners[2]);
  }
  return mesh;
}

}  // namespace

bool surface_reconstruction_available() noexcept { return true; }

SurfaceMesh reconstruct_surface(std::span<const SurfaceSample> samples, const SurfaceReconstructionSettings& settings,
    std::stop_token stop, const std::function<void(float)>& progress) {
  if (samples.size() < kMinimumSamples) {
    throw std::runtime_error("A surface needs at least " + std::to_string(kMinimumSamples) + " points");
  }
  const auto cube = solver_cube(samples);
  if (!(cube.side > 0) || !std::isfinite(cube.side)) throw std::runtime_error("The points have no extent to build a surface on");
  const float spacing = median_spacing(samples);
  auto resolution = choose_resolution(samples, cube, spacing, settings);
  const Support support(samples, cube, spacing, settings.support);
  if (progress) progress(0.05f);
  if (stop.stop_requested()) throw SurfaceReconstructionStopped{};

  // The library's thread pool is process-wide state.
  static std::mutex one_at_a_time;
  const std::scoped_lock lock(one_at_a_time);
  PoissonRecon::ThreadPool::ParallelizationType = PoissonRecon::ThreadPool::ASYNC;

  // The plan is an estimate: a mesh that still exceeds the limits is solved one level coarser.
  for (;; --resolution.depth) {
    const auto raw = solve(samples, resolution, stop, progress);
    auto mesh = finish(raw, support, resolution.depth);
    const bool fits = mesh.triangle_count() <= settings.max_triangles && mesh.vertex_count() <= settings.max_vertices;
    if (fits || resolution.depth <= kMinimumDepth) {
      if (!fits) throw std::runtime_error("The surface has too many triangles; select a smaller part");
      if (mesh.triangle_count() == 0) throw std::runtime_error("No surface could be built from these points");
      if (progress) progress(1);
      return mesh;
    }
  }
}

}  // namespace vecto::core
