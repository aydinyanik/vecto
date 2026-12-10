// Relighting data of a decoded capture (gaussian-splats.md section 6, GS-004): the Exact
// normal of every splat and the capture's median luminance, derived once from the packed
// records while the decode job still owns the source.
//
// Exact normals: the centres are bucketed in a uniform grid whose cell size is tuned so a
// cell holds a handful of splats; each splat takes its kNeighbours nearest centres from the
// 27 cells around it and its normal is the smallest principal axis of their covariance.
// Principal axes have no sign, so the normals are then propagated across the nearest-
// neighbour graph, smoothest links first, starting outward from the robust bounds' centre.
#include "splat_pack.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

constexpr std::size_t kNeighbours = 16;  // PCA neighbourhood, the splat itself included.
constexpr std::size_t kLinks = 6;        // Nearest neighbours kept for orientation.
constexpr std::uint32_t kNoLink = 0xffffffffU;
constexpr float kShC0 = 0.28209479177387814F;
constexpr unsigned kGridBits = 21;
constexpr std::uint64_t kGridMask = (std::uint64_t{1} << kGridBits) - 1;

using Vec3 = std::array<float, 3>;

float dot(const Vec3& a, const Vec3& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross(const std::array<double, 3>& a, const std::array<double, 3>& b) {
  return {static_cast<float>(a[1] * b[2] - a[2] * b[1]), static_cast<float>(a[2] * b[0] - a[0] * b[2]),
          static_cast<float>(a[0] * b[1] - a[1] * b[0])};
}

Vec3 centre_of(const GaussianSplatSource& source, std::size_t index) {
  const auto* base = source.base.data() + index * kSplatBaseWords;
  return {std::bit_cast<float>(base[0]), std::bit_cast<float>(base[1]), std::bit_cast<float>(base[2])};
}

// Runs body(first, last) over [0, count) on every core, in blocks taken as workers free up
// (cells differ in cost). The body must not throw; it should return early on `stop`.
template <class Body>
void parallel(std::size_t count, std::size_t block, const Body& body) {
  const std::size_t blocks = (count + block - 1) / block;
  const std::size_t workers = std::min<std::size_t>(std::max(1U, std::thread::hardware_concurrency()), blocks);
  std::atomic<std::size_t> next{0};
  const auto run = [&] {
    for (std::size_t b = next++; b < blocks; b = next++) body(b * block, std::min(count, (b + 1) * block));
  };
  if (workers <= 1) {
    run();
    return;
  }
  std::vector<std::jthread> threads;
  threads.reserve(workers - 1);
  for (std::size_t i = 1; i < workers; ++i) threads.emplace_back(run);
  run();
}

void stop_check(std::stop_token stop) {
  if (stop.stop_requested()) throw GaussianSplatCancelled{};
}

// --- Median luminance ------------------------------------------------------------------

float srgb_to_linear(float value) {
  return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

float luminance(float r, float g, float b) {
  return 0.2126F * r + 0.7152F * g + 0.0722F * b;
}

float median(std::vector<float>& values) {
  const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
  std::nth_element(values.begin(), middle, values.end());
  return std::max(*middle, 1e-4F);
}

void derive_medians(GaussianSplatSource& source) {
  std::vector<float> as_srgb(source.count), as_linear(source.count);
  parallel(source.count, 65536, [&](std::size_t first, std::size_t last) {
    for (std::size_t i = first; i < last; ++i) {
      const auto sh0 = splat_at(source, i).sh0;
      Vec3 colour{};
      for (std::size_t c = 0; c < 3; ++c) colour[c] = std::max(kShC0 * sh0[c] + 0.5F, 0.0F);
      as_linear[i] = luminance(colour[0], colour[1], colour[2]);
      as_srgb[i] = luminance(srgb_to_linear(colour[0]), srgb_to_linear(colour[1]), srgb_to_linear(colour[2]));
    }
  });
  source.median_luminance_srgb = median(as_srgb);
  source.median_luminance_linear = median(as_linear);
}

// --- Grid ------------------------------------------------------------------------------

struct Grid final {
  float cell{};
  Vec3 origin{};
  std::vector<std::uint64_t> keys;    // Occupied cells, ascending.
  std::vector<std::uint32_t> starts;  // keys.size() + 1 offsets into `order`.
  std::vector<std::uint32_t> order;   // Splat indices grouped by cell: slot -> splat.
  std::vector<Vec3> points;           // Centres in slot order, so neighbour scans stay local.

  [[nodiscard]] std::uint64_t key(const Vec3& point) const {
    std::uint64_t key = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const float at = std::floor((point[axis] - origin[axis]) / cell);
      const auto clamped = static_cast<std::uint64_t>(std::clamp(at, 0.0F, static_cast<float>(kGridMask)));
      key |= clamped << (kGridBits * axis);
    }
    return key;
  }

  // The cell index of `key`, or keys.size() when no splat lies in it.
  [[nodiscard]] std::size_t find(std::uint64_t key) const {
    const auto found = std::lower_bound(keys.begin(), keys.end(), key);
    return found != keys.end() && *found == key ? static_cast<std::size_t>(found - keys.begin()) : keys.size();
  }
};

// Sorts splat indices by cell key: least-significant-digit radix sort, 16-bit digits.
void sort_by_key(std::vector<std::uint64_t>& keys, std::vector<std::uint32_t>& order) {
  const std::size_t n = keys.size();
  std::vector<std::uint64_t> key_scratch(n);
  std::vector<std::uint32_t> order_scratch(n);
  std::vector<std::uint32_t> counts(65536);
  for (unsigned shift = 0; shift < 3 * kGridBits; shift += 16) {
    std::fill(counts.begin(), counts.end(), 0U);
    for (const auto key : keys) ++counts[(key >> shift) & 0xffffU];
    std::uint32_t sum = 0;
    for (auto& count : counts) sum += std::exchange(count, sum);
    for (std::size_t i = 0; i < n; ++i) {
      const auto at = counts[(keys[i] >> shift) & 0xffffU]++;
      key_scratch[at] = keys[i];
      order_scratch[at] = order[i];
    }
    keys.swap(key_scratch);
    order.swap(order_scratch);
  }
}

Grid build_grid(const GaussianSplatSource& source, float cell) {
  Grid grid;
  grid.cell = cell;
  grid.origin = source.bounds.minimum;
  std::vector<std::uint64_t> keys(source.count);
  grid.order.resize(source.count);
  parallel(source.count, 65536, [&](std::size_t first, std::size_t last) {
    for (std::size_t i = first; i < last; ++i) {
      keys[i] = grid.key(centre_of(source, i));
      grid.order[i] = static_cast<std::uint32_t>(i);
    }
  });
  sort_by_key(keys, grid.order);
  for (std::size_t i = 0; i < keys.size(); ++i) {
    if (i == 0 || keys[i] != keys[i - 1]) {
      grid.keys.push_back(keys[i]);
      grid.starts.push_back(static_cast<std::uint32_t>(i));
    }
  }
  grid.starts.push_back(static_cast<std::uint32_t>(keys.size()));
  grid.points.resize(source.count);
  parallel(source.count, 65536, [&](std::size_t first, std::size_t last) {
    for (std::size_t slot = first; slot < last; ++slot) grid.points[slot] = centre_of(source, grid.order[slot]);
  });
  return grid;
}

// The mean number of splats sharing a splat's cell at `cell`, estimated from every kSample-th
// splat. A cell of n splats holds about Poisson(n / kSample) samples, whose mean square over
// mean is n / kSample + 1, so the sampled mean overstates by one before scaling back.
double occupancy(const GaussianSplatSource& source, const Grid& shape, float cell) {
  constexpr std::size_t kSample = 16;
  Grid probe;
  probe.cell = cell;
  probe.origin = shape.origin;
  std::vector<std::uint64_t> keys;
  keys.reserve(source.count / kSample + 1);
  for (std::size_t i = 0; i < source.count; i += kSample) keys.push_back(probe.key(centre_of(source, i)));
  std::sort(keys.begin(), keys.end());
  double sum = 0;
  for (std::size_t i = 0; i < keys.size();) {
    std::size_t j = i;
    while (j < keys.size() && keys[j] == keys[i]) ++j;
    const double n = static_cast<double>(j - i);
    sum += n * n;
    i = j;
  }
  if (keys.empty()) return 0;
  return static_cast<double>(kSample) * std::max(sum / static_cast<double>(keys.size()) - 1, 0.0);
}

// A cell holding about eight splats keeps the 27-cell neighbourhood near 100 candidates on a
// surface and still covers kNeighbours. Surfaces fill cells with the square of the cell size,
// volumes with its cube; the 2.5 power settles either within a few sampled probes, and only
// the chosen size is built in full.
Grid tuned_grid(const GaussianSplatSource& source, std::stop_token stop) {
  const auto& robust = source.robust;
  double volume = 1;
  double largest = 0;
  double smallest_cell = 0;  // Keeps the full bounds within the key's 21 bits per axis.
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const double extent = std::max<double>(robust.maximum[axis] - robust.minimum[axis], 1e-6);
    volume *= extent;
    largest = std::max(largest, extent);
    const double full = source.bounds.maximum[axis] - source.bounds.minimum[axis];
    smallest_cell = std::max(smallest_cell, full / static_cast<double>(kGridMask));
  }
  Grid shape;
  shape.origin = source.bounds.minimum;
  double cell = std::max(2 * std::cbrt(volume / static_cast<double>(source.count)), smallest_cell);
  for (int attempt = 0; attempt < 6; ++attempt) {
    stop_check(stop);
    const double mean = occupancy(source, shape, static_cast<float>(cell));
    if (mean >= 4 && mean <= 16) break;
    const double next = std::clamp(cell * std::pow(8 / std::max(mean, 0.25), 1 / 2.5), smallest_cell, largest);
    if (next == cell) break;
    cell = next;
  }
  return build_grid(source, static_cast<float>(cell));
}

// --- Principal-component normal --------------------------------------------------------

// The thinnest axis of splat `index` (the Fast normal without its camera turn).
Vec3 thinnest_axis(const GaussianSplatSource& source, std::size_t index) {
  const auto splat = splat_at(source, index);
  const auto [w, x, y, z] = splat.rotation;
  const std::array<Vec3, 3> columns{{{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)},
                                     {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
                                     {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}}};
  const auto& s = splat.scale;
  const std::size_t axis = s[0] <= s[1] && s[0] <= s[2] ? 0 : (s[1] <= s[2] ? 1 : 2);
  return columns[axis];
}

// The eigenvector of the smallest eigenvalue of the symmetric matrix (a00 a01 a02 a11 a12 a22),
// or nullopt when the neighbourhood has no thin direction (a line, a point or a ball).
std::optional<Vec3> smallest_axis(const std::array<double, 6>& a) {
  const double p1 = a[1] * a[1] + a[2] * a[2] + a[4] * a[4];
  const double q = (a[0] + a[3] + a[5]) / 3;
  const double d0 = a[0] - q, d1 = a[3] - q, d2 = a[5] - q;
  const double p = std::sqrt((d0 * d0 + d1 * d1 + d2 * d2 + 2 * p1) / 6);
  if (!(p > 1e-30)) return std::nullopt;
  const double b00 = d0 / p, b11 = d1 / p, b22 = d2 / p, b01 = a[1] / p, b02 = a[2] / p, b12 = a[4] / p;
  const double r = 0.5 * (b00 * (b11 * b22 - b12 * b12) - b01 * (b01 * b22 - b12 * b02) + b02 * (b01 * b12 - b11 * b02));
  const double phi = std::acos(std::clamp(r, -1.0, 1.0)) / 3;
  const double smallest = q + 2 * p * std::cos(phi + 2 * std::numbers::pi / 3);
  const double middle = 3 * q - (q + 2 * p * std::cos(phi)) - smallest;
  // A neighbourhood is flat when its thinnest spread is clearly below the next one.
  if (!(smallest < 0.5 * middle)) return std::nullopt;
  const std::array<double, 3> r0{a[0] - smallest, a[1], a[2]};
  const std::array<double, 3> r1{a[1], a[3] - smallest, a[4]};
  const std::array<double, 3> r2{a[2], a[4], a[5] - smallest};
  Vec3 best{};
  float best_length = 0;
  for (const auto& candidate : {cross(r0, r1), cross(r0, r2), cross(r1, r2)}) {
    const float length = dot(candidate, candidate);
    if (length > best_length) {
      best = candidate;
      best_length = length;
    }
  }
  if (!(best_length > 0)) return std::nullopt;
  const float inverse = 1 / std::sqrt(best_length);
  return Vec3{best[0] * inverse, best[1] * inverse, best[2] * inverse};
}

// Per grid slot (Grid::order maps a slot to its splat).
struct Neighbourhoods final {
  std::vector<Vec3> normals;
  std::vector<std::uint32_t> links;  // kLinks slots per slot, nearest first; kNoLink pads.
};

Neighbourhoods principal_normals(const GaussianSplatSource& source, const Grid& grid, std::stop_token stop) {
  Neighbourhoods result;
  result.normals.resize(source.count);
  result.links.assign(source.count * kLinks, kNoLink);
  const std::size_t cells = grid.keys.size();
  parallel(cells, 256, [&](std::size_t first, std::size_t last) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
    std::array<std::pair<float, std::uint32_t>, kNeighbours> nearest{};
    for (std::size_t c = first; c < last && !stop.stop_requested(); ++c) {
      ranges.clear();
      const auto key = grid.keys[c];
      for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            std::uint64_t neighbour = 0;
            bool inside = true;
            const std::array<int, 3> step{dx, dy, dz};
            for (std::size_t axis = 0; axis < 3; ++axis) {
              const auto at = static_cast<std::int64_t>((key >> (kGridBits * axis)) & kGridMask) + step[axis];
              inside = inside && at >= 0 && at <= static_cast<std::int64_t>(kGridMask);
              neighbour |= static_cast<std::uint64_t>(std::max<std::int64_t>(at, 0)) << (kGridBits * axis);
            }
            const auto found = inside ? grid.find(neighbour) : cells;
            if (found < cells) ranges.emplace_back(grid.starts[found], grid.starts[found + 1]);
          }
        }
      }
      for (auto self = grid.starts[c]; self < grid.starts[c + 1]; ++self) {
        const auto at = grid.points[self];
        std::size_t found = 0;
        for (const auto& [begin, end] : ranges) {
          for (auto other = begin; other < end; ++other) {
            const auto& point = grid.points[other];
            const Vec3 d{point[0] - at[0], point[1] - at[1], point[2] - at[2]};
            const float distance = dot(d, d);
            if (found == kNeighbours && distance >= nearest[kNeighbours - 1].first) continue;
            std::size_t k = found < kNeighbours ? found++ : kNeighbours - 1;
            while (k > 0 && nearest[k - 1].first > distance) {
              nearest[k] = nearest[k - 1];
              --k;
            }
            nearest[k] = {distance, other};
          }
        }
        std::size_t link = 0;
        for (std::size_t k = 0; k < found && link < kLinks; ++k) {
          if (nearest[k].second != self) result.links[self * kLinks + link++] = nearest[k].second;
        }
        std::optional<Vec3> normal;
        if (found >= 4) {
          std::array<double, 3> mean{};
          for (std::size_t k = 0; k < found; ++k) {
            const auto& point = grid.points[nearest[k].second];
            for (std::size_t axis = 0; axis < 3; ++axis) mean[axis] += point[axis];
          }
          for (auto& value : mean) value /= static_cast<double>(found);
          std::array<double, 6> covariance{};
          for (std::size_t k = 0; k < found; ++k) {
            const auto& point = grid.points[nearest[k].second];
            const double x = point[0] - mean[0], y = point[1] - mean[1], z = point[2] - mean[2];
            covariance[0] += x * x;
            covariance[1] += x * y;
            covariance[2] += x * z;
            covariance[3] += y * y;
            covariance[4] += y * z;
            covariance[5] += z * z;
          }
          normal = smallest_axis(covariance);
        }
        result.normals[self] = normal ? *normal : thinnest_axis(source, grid.order[self]);
      }
    }
  });
  stop_check(stop);
  return result;
}

// --- Consistent orientation ------------------------------------------------------------

// Flips normals so linked splats agree, visiting the smoothest links first (a bucketed
// version of the classic minimum-spanning-tree propagation). Each component starts from its
// splat farthest from the robust centre, turned outward.
void orient(const GaussianSplatSource& source, const Grid& grid, Neighbourhoods& hoods, std::stop_token stop) {
  const std::size_t n = source.count;
  Vec3 centre{};
  for (std::size_t axis = 0; axis < 3; ++axis)
    centre[axis] = 0.5F * (source.robust.minimum[axis] + source.robust.maximum[axis]);
  const auto outward = [&](std::uint32_t slot) {
    const auto& point = grid.points[slot];
    return Vec3{point[0] - centre[0], point[1] - centre[1], point[2] - centre[2]};
  };
  // The main component starts from the outermost splat; any component it does not reach starts
  // at its first slot in grid order, also turned outward.
  std::uint32_t outermost = 0;
  float farthest = -1;
  for (std::uint32_t slot = 0; slot < n; ++slot) {
    const auto d = outward(slot);
    if (dot(d, d) > farthest) {
      farthest = dot(d, d);
      outermost = slot;
    }
  }

  constexpr std::size_t kBuckets = 4;
  const auto bucket_of = [](float agreement) -> std::size_t {
    return agreement >= 0.95F ? 0 : agreement >= 0.8F ? 1 : agreement >= 0.5F ? 2 : 3;
  };
  std::vector<std::uint8_t> state(n, 0xff);  // Best bucket queued; 0xfe once oriented.
  constexpr std::uint8_t kOriented = 0xfe;
  std::array<std::vector<std::pair<std::uint32_t, std::uint32_t>>, kBuckets> queues;  // (slot, from)
  const auto push_links = [&](std::uint32_t from) {
    for (std::size_t m = 0; m < kLinks; ++m) {
      const auto to = hoods.links[from * kLinks + m];
      if (to == kNoLink || state[to] == kOriented) continue;
      const auto bucket = static_cast<std::uint8_t>(bucket_of(std::abs(dot(hoods.normals[from], hoods.normals[to]))));
      if (bucket >= state[to]) continue;
      state[to] = bucket;
      queues[bucket].emplace_back(to, from);
    }
  };
  std::size_t visited = 0;
  for (std::size_t next = 0; next <= n; ++next) {
    const auto seed = next == 0 ? outermost : static_cast<std::uint32_t>(next - 1);
    if (state[seed] == kOriented) continue;
    if ((++visited & 0xffffU) == 0) stop_check(stop);
    auto& normal = hoods.normals[seed];
    if (dot(normal, outward(seed)) < 0) normal = {-normal[0], -normal[1], -normal[2]};
    state[seed] = kOriented;
    push_links(seed);
    for (;;) {
      auto queue = std::ranges::find_if(queues, [](const auto& q) { return !q.empty(); });
      if (queue == queues.end()) break;
      const auto [slot, from] = queue->back();
      queue->pop_back();
      if (state[slot] == kOriented) continue;
      if ((++visited & 0xffffU) == 0) stop_check(stop);
      auto& turned = hoods.normals[slot];
      if (dot(turned, hoods.normals[from]) < 0) turned = {-turned[0], -turned[1], -turned[2]};
      state[slot] = kOriented;
      push_links(slot);
    }
  }
}

}  // namespace

// Octahedral encoding of a unit vector into two snorm16 halves.
std::uint32_t encode_splat_normal(const std::array<float, 3>& normal) {
  const float sum = std::abs(normal[0]) + std::abs(normal[1]) + std::abs(normal[2]);
  float x = normal[0] / sum, y = normal[1] / sum;
  if (normal[2] < 0) {
    const float folded_x = (1 - std::abs(y)) * (x >= 0 ? 1.0F : -1.0F);
    const float folded_y = (1 - std::abs(x)) * (y >= 0 ? 1.0F : -1.0F);
    x = folded_x;
    y = folded_y;
  }
  return splat_pack::pack(splat_pack::snorm16(x), splat_pack::snorm16(y));
}

std::array<float, 3> splat_normal_at(const GaussianSplatSource& source, std::size_t index) {
  const auto word = source.normals.at(index);
  float x = splat_pack::from_snorm16(splat_pack::low_half(word));
  float y = splat_pack::from_snorm16(splat_pack::high_half(word));
  const float z = 1 - std::abs(x) - std::abs(y);
  if (z < 0) {
    const float unfolded_x = (1 - std::abs(y)) * (x >= 0 ? 1.0F : -1.0F);
    const float unfolded_y = (1 - std::abs(x)) * (y >= 0 ? 1.0F : -1.0F);
    x = unfolded_x;
    y = unfolded_y;
  }
  const float length = std::sqrt(x * x + y * y + z * z);
  return {x / length, y / length, z / length};
}

void derive_splat_relighting(GaussianSplatSource& source, const ResourceBudget& budget, std::stop_token stop) {
  if (source.count == 0) return;
  // A file that carries a measured normal for every point (Vecto's Dense Point Cloud) keeps them.
  if (source.normals.size() == source.count) {
    derive_medians(source);
    return;
  }
  // Grid keys, order and centres, per-splat normals, links and orientation queues at their peak.
  const std::size_t scratch = source.count * (2 * sizeof(std::uint64_t) + 4 * sizeof(std::uint32_t) +
                                              2 * sizeof(Vec3) + kLinks * sizeof(std::uint32_t) +
                                              4 * 2 * sizeof(std::uint32_t));
  auto lease = budget.reserve(scratch + source.count * sizeof(std::uint32_t), "Gaussian Splat normals");
  derive_medians(source);
  stop_check(stop);
  const auto grid = tuned_grid(source, stop);
  auto hoods = principal_normals(source, grid, stop);
  orient(source, grid, hoods, stop);
  source.normals.resize(source.count);
  parallel(source.count, 65536, [&](std::size_t first, std::size_t last) {
    for (std::size_t slot = first; slot < last; ++slot) source.normals[grid.order[slot]] = encode_splat_normal(hoods.normals[slot]);
  });
}

}  // namespace vecto::core
