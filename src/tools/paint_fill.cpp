#include "vecto/core/paint_fill.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

// Fill regions (docs/features/fill.md section 4). Walls are pixels that differ
// from the clicked color; gap closing is a morphological closing of the walls by
// half the gap size. The flood runs on the open pixels of the closed walls, then
// a two-sided chamfer distance race through the closed band and the walls hands
// each contested pixel to the nearer side: closure bands split at their middle,
// and lines are covered up to their center.
namespace vecto::core {
namespace {
constexpr int S = kPaintTileSize;
int tile_coord(int p) { return p >= 0 ? p / S : (p + 1) / S - 1; }

std::vector<PaintTileKey> keys_touching(PixelRect r) {
  std::vector<PaintTileKey> keys;
  if (r.empty()) return keys;
  for (int y = tile_coord(r.y); y <= tile_coord(r.y + r.height - 1); ++y)
    for (int x = tile_coord(r.x); x <= tile_coord(r.x + r.width - 1); ++x) keys.push_back({x, y});
  return keys;
}

int difference(const std::array<std::uint8_t, 4>& a, const std::array<std::uint8_t, 4>& b) {
  int out = 0;
  for (std::size_t c = 0; c < 4; ++c) out = std::max(out, std::abs(int(a[c]) - int(b[c])));
  return out;
}

// Alpha-weighted sRGB bytes, as Color pixel selection compares them.
std::array<std::uint8_t, 4> weighted(const std::array<std::uint8_t, 4>& straight) {
  const int a = straight[3];
  return {std::uint8_t(straight[0] * a / 255), std::uint8_t(straight[1] * a / 255),
          std::uint8_t(straight[2] * a / 255), std::uint8_t(a)};
}

// Squared Euclidean distance transform (Felzenszwalb-Huttenlocher), in place:
// `d` holds 0 at features and kFar elsewhere on entry.
constexpr float kFar = 1.0e20F;
void distance_1d(const float* f, int n, float* d, int* v, double* z) {
  int k = 0;
  v[0] = 0;
  z[0] = -kFar;
  z[1] = kFar;
  const auto intersection = [&](int q, int p) {
    return ((double(f[q]) + double(q) * q) - (double(f[p]) + double(p) * p)) / (2.0 * (q - p));
  };
  for (int q = 1; q < n; ++q) {
    double s = intersection(q, v[k]);
    while (k > 0 && s <= z[k]) s = intersection(q, v[--k]);
    ++k;
    v[k] = q;
    z[k] = s;
    z[k + 1] = kFar;
  }
  k = 0;
  for (int q = 0; q < n; ++q) {
    while (z[k + 1] < double(q)) ++k;
    const float dq = float(q - v[k]);
    d[q] = dq * dq + f[v[k]];
  }
}

void squared_distance(std::vector<float>& field, int width, int height, std::stop_token stop) {
  // Columns in blocks, so each row read fills a whole cache line; then rows.
  constexpr int block = 16;
  const auto n = std::size_t(height), stride = std::size_t(width);
  parallel_work(std::size_t((width + block - 1) / block), stride * n, [&](std::size_t b) {
    if (stop.stop_requested()) return;
    const int x0 = int(b) * block, count = std::min(block, width - x0);
    std::vector<float> f(n * block), d(n);
    std::vector<double> z(n + 1);
    std::vector<int> v(n);
    for (std::size_t y = 0; y < n; ++y)
      for (int c = 0; c < count; ++c) f[std::size_t(c) * n + y] = field[y * stride + std::size_t(x0 + c)];
    for (int c = 0; c < count; ++c) {
      distance_1d(f.data() + std::size_t(c) * n, height, d.data(), v.data(), z.data());
      std::copy(d.begin(), d.end(), f.begin() + std::ptrdiff_t(std::size_t(c) * n));
    }
    for (std::size_t y = 0; y < n; ++y)
      for (int c = 0; c < count; ++c) field[y * stride + std::size_t(x0 + c)] = std::min(f[std::size_t(c) * n + y], kFar);
  });
  parallel_work(n, stride * n, [&](std::size_t line) {
    if (stop.stop_requested()) return;
    std::vector<float> f(field.begin() + std::ptrdiff_t(line * stride), field.begin() + std::ptrdiff_t((line + 1) * stride));
    std::vector<float> d(stride);
    std::vector<double> z(stride + 1);
    std::vector<int> v(stride);
    distance_1d(f.data(), width, d.data(), v.data(), z.data());
    for (std::size_t x = 0; x < stride; ++x) field[line * stride + x] = std::min(d[x], kFar);
  });
  if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
}

// Inclusive pixel bounds.
struct Box {
  int x0{std::numeric_limits<int>::max()}, y0{std::numeric_limits<int>::max()};
  int x1{std::numeric_limits<int>::min()}, y1{std::numeric_limits<int>::min()};
  void add(int x, int y) noexcept { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
  void add(const Box& b) noexcept { if (!b.empty()) { add(b.x0, b.y0); add(b.x1, b.y1); } }
  [[nodiscard]] bool empty() const noexcept { return x1 < x0 || y1 < y0; }
  [[nodiscard]] Box grown(int by, int w, int h) const noexcept {
    return {std::max(0, x0 - by), std::max(0, y0 - by), std::min(w - 1, x1 + by), std::min(h - 1, y1 + by)};
  }
};

// Sides in the distance races.
enum Side : std::uint8_t { none, mine, other };
// Region marks are the result's part flags: a click inside the flood reuses it.
constexpr std::uint8_t kRegion = PaintFillRegion::kCovered | PaintFillRegion::kFlood;
constexpr std::uint8_t kBandClaim = PaintFillRegion::kCovered;
constexpr std::uint8_t kWallClaim = PaintFillRegion::kCovered | PaintFillRegion::kUnderLines;

std::shared_ptr<const PixelSelectionContours> outline_of(PixelRect bounds, std::vector<std::uint8_t> mask, std::stop_token stop) {
  if (std::ranges::none_of(mask, [](std::uint8_t v) { return v != 0; })) return nullptr;
  try {
    return PixelMask(bounds, std::move(mask), stop).contours();
  } catch (const std::exception&) {
    if (stop.stop_requested()) throw;
    return nullptr;  // too complex to outline: the fill itself still applies
  }
}

// Labels the open pixels' horizontal runs by 4-connected area (union-find).
void label_open_runs(PaintFillWalls& walls, std::stop_token stop) {
  const int w = walls.domain.width, h = walls.domain.height;
  std::vector<std::vector<PaintFillWalls::Run>> rows(static_cast<std::size_t>(h));
  parallel_work(std::size_t(h), std::size_t(w) * std::size_t(h), [&](std::size_t y) {
    if (stop.stop_requested()) return;
    const auto* row = walls.state.data() + y * std::size_t(w);
    for (int x = 0; x < w;) {
      if (row[x] & PaintFillWalls::kClosed) { ++x; continue; }
      const int x0 = x;
      while (x < w && !(row[x] & PaintFillWalls::kClosed)) ++x;
      rows[y].push_back({x0, x, 0});
    }
  });
  if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
  walls.row_start.assign(std::size_t(h) + 1, 0);
  for (std::size_t y = 0; y < rows.size(); ++y) walls.row_start[y + 1] = walls.row_start[y] + std::uint32_t(rows[y].size());
  walls.runs.clear();
  walls.runs.reserve(walls.row_start.back());
  for (auto& row : rows) walls.runs.insert(walls.runs.end(), row.begin(), row.end());
  std::vector<std::uint32_t> parent(walls.runs.size());
  for (std::uint32_t i = 0; i < parent.size(); ++i) parent[i] = i;
  const auto find = [&](std::uint32_t i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  };
  for (int y = 1; y < h; ++y) {
    auto a = walls.row_start[std::size_t(y) - 1], b = walls.row_start[std::size_t(y)];
    const auto a_end = b, b_end = walls.row_start[std::size_t(y) + 1];
    while (a < a_end && b < b_end) {
      const auto& above = walls.runs[a];
      const auto& here = walls.runs[b];
      if (above.x0 < here.x1 && here.x0 < above.x1) {
        const auto ra = find(a), rb = find(b);
        if (ra != rb) parent[std::max(ra, rb)] = std::min(ra, rb);
      }
      if (above.x1 < here.x1) ++a; else ++b;
    }
  }
  std::vector<std::uint32_t> label(walls.runs.size(), std::numeric_limits<std::uint32_t>::max());
  walls.label_bounds.clear();
  for (int y = 0; y < h; ++y)
    for (auto r = walls.row_start[std::size_t(y)]; r < walls.row_start[std::size_t(y) + 1]; ++r) {
      auto& id = label[find(r)];
      if (id == std::numeric_limits<std::uint32_t>::max()) {
        id = std::uint32_t(walls.label_bounds.size());
        walls.label_bounds.push_back({walls.runs[r].x0, y, walls.runs[r].x1 - 1, y});
      }
      auto& run = walls.runs[r];
      run.label = id;
      auto& box = walls.label_bounds[id];
      box = {std::min(box[0], run.x0), box[1], std::max(box[2], run.x1 - 1), y};
    }
}

// Gap closing (docs/features/fill.md section 4): only where a line ends. The
// walls are thinned to centerlines; each centerline end (not a short spur) is
// bridged to the nearest other line ahead of it within the gap, so separate
// closed shapes are never joined just because they are close. Bridges are
// closed pixels, which the region races split like any other closure.
void bridge_line_ends(PaintFillWalls& walls, Box wall_box, std::stop_token stop) {
  const auto d = walls.domain;
  const int reach = int(std::ceil(walls.gap));
  // Lines are thinner than this; thicker walls (filled areas) are never line ends.
  constexpr int kLineHalfWidth = 48;
  const auto window = wall_box.grown(1, d.width, d.height);
  const int ww = window.x1 - window.x0 + 1, wh = window.y1 - window.y0 + 1;
  const auto local = [&](int x, int y) { return std::size_t(y - window.y0) * std::size_t(ww) + std::size_t(x - window.x0); };
  const auto wall = [&](int x, int y) {
    return x >= 0 && y >= 0 && x < d.width && y < d.height &&
        (walls.state[std::size_t(y) * std::size_t(d.width) + std::size_t(x)] & PaintFillWalls::kWall);
  };
  // Half thickness: distance from each wall pixel to the nearest open pixel.
  std::vector<float> depth(std::size_t(ww) * std::size_t(wh));
  for (int y = window.y0; y <= window.y1; ++y)
    for (int x = window.x0; x <= window.x1; ++x) depth[local(x, y)] = wall(x, y) ? kFar : 0.F;
  squared_distance(depth, ww, wh, stop);
  // Zhang-Suen thinning of the line-like walls, visiting only border pixels.
  std::vector<std::uint8_t> skeleton(depth.size());
  for (std::size_t i = 0; i < depth.size(); ++i)
    skeleton[i] = depth[i] > 0 && depth[i] <= float(kLineHalfWidth * kLineHalfWidth) ? 1 : 0;
  const auto on = [&](int x, int y) {
    return x >= window.x0 && y >= window.y0 && x <= window.x1 && y <= window.y1 && skeleton[local(x, y)];
  };
  constexpr std::array<std::pair<int, int>, 8> ring{{{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}}};
  std::vector<std::uint32_t> border, removed, next;
  std::vector<std::uint32_t> stamp(depth.size());
  std::uint32_t generation = 1;
  for (int y = window.y0; y <= window.y1; ++y)
    for (int x = window.x0; x <= window.x1; ++x)
      if (on(x, y) && (!on(x, y - 1) || !on(x + 1, y) || !on(x, y + 1) || !on(x - 1, y))) border.push_back(std::uint32_t(local(x, y)));
  for (bool changed = true; changed;) {
    changed = false;
    for (int pass = 0; pass < 2; ++pass) {
      if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
      removed.clear();
      for (const auto i : border) {
        if (!skeleton[i]) continue;
        const int x = window.x0 + int(i % std::uint32_t(ww)), y = window.y0 + int(i / std::uint32_t(ww));
        std::array<int, 8> p{};
        int count = 0, transitions = 0;
        for (std::size_t k = 0; k < 8; ++k) { p[k] = on(x + ring[k].first, y + ring[k].second); count += p[k]; }
        for (std::size_t k = 0; k < 8; ++k) transitions += !p[k] && p[(k + 1) % 8];
        // p[0..7] are N, NE, E, SE, S, SW, W, NW.
        const bool first = pass == 0 ? !(p[0] && p[2] && p[4]) && !(p[2] && p[4] && p[6])
                                     : !(p[0] && p[2] && p[6]) && !(p[0] && p[4] && p[6]);
        if (count >= 2 && count <= 6 && transitions == 1 && first) removed.push_back(i);
      }
      if (removed.empty()) continue;
      changed = true;
      for (const auto i : removed) skeleton[i] = 0;
      ++generation;
      next.clear();
      for (const auto i : border)
        if (skeleton[i] && stamp[i] != generation) { stamp[i] = generation; next.push_back(i); }
      for (const auto i : removed) {
        const int x = window.x0 + int(i % std::uint32_t(ww)), y = window.y0 + int(i / std::uint32_t(ww));
        for (const auto& [dx, dy] : ring)
          if (on(x + dx, y + dy) && stamp[local(x + dx, y + dy)] != generation) {
            stamp[local(x + dx, y + dy)] = generation;
            next.push_back(std::uint32_t(local(x + dx, y + dy)));
          }
      }
      border.swap(next);
    }
  }
  // The skeleton neighbors of (x, y) not yet walked, as runs around the ring:
  // one run is a line continuing (staircases included), two or more a junction.
  struct Step { int runs, x, y; };
  const auto step_from = [&](int x, int y, const std::vector<std::pair<int, int>>& walked) -> Step {
    std::array<bool, 8> p{};
    for (std::size_t k = 0; k < 8; ++k) {
      const int nx = x + ring[k].first, ny = y + ring[k].second;
      p[k] = on(nx, ny) && std::ranges::find(walked, std::pair{nx, ny}) == walked.end();
    }
    int runs = 0, best = -1;
    for (std::size_t k = 0; k < 8; ++k) {
      runs += p[k] && !p[(k + 7) % 8];
      if (p[k] && (best < 0 || (k % 2 == 0 && best % 2 == 1))) best = int(k);  // orthogonal first
    }
    if (best < 0) return {0, x, y};
    return {runs, x + ring[std::size_t(best)].first, y + ring[std::size_t(best)].second};
  };
  // Line ends: centerline pixels whose neighbors form one run, on a branch longer
  // than the line is wide (shorter branches are thinning spurs at corners).
  struct End { int x, y; double dx, dy, half; };
  std::vector<End> ends;
  std::vector<std::pair<int, int>> walked;
  for (int y = window.y0; y <= window.y1; ++y)
    for (int x = window.x0; x <= window.x1; ++x) {
      if (!on(x, y)) continue;
      walked.assign(1, {x, y});
      if (const auto first = step_from(x, y, walked); first.runs != 1) continue;
      const double half = std::sqrt(double(depth[local(x, y)]));
      const int spur = int(std::ceil(half)) + 4, walk = spur + int(std::ceil(half)) * 2;
      int cx = x, cy = y, steps = 0;
      bool junction = false;
      while (steps < walk) {
        const auto step = step_from(cx, cy, walked);
        if (step.runs != 1) { junction = step.runs > 1; break; }
        // Pixels beside the step belong to the same staircase.
        for (const auto& [dx, dy] : ring)
          if (on(cx + dx, cy + dy)) walked.emplace_back(cx + dx, cy + dy);
        cx = step.x; cy = step.y; ++steps;
      }
      if ((junction && steps < spur) || (!junction && steps < walk && steps < 3)) continue;  // spur or speck
      const double length = std::hypot(double(x - cx), double(y - cy));
      if (length <= 0) continue;
      ends.push_back({x, y, (x - cx) / length, (y - cy) / length, half});
    }
  // Bridge each end to the nearest wall ahead of it that is not its own line
  // near the end (the walls reachable from it inside the search disk).
  for (const auto& end : ends) {
    if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
    const int r = reach + int(std::ceil(end.half)) + 1, side = 2 * r + 1;
    std::vector<std::uint8_t> own(std::size_t(side) * std::size_t(side));
    const auto disk = [&](int x, int y) { return (x - end.x) * (x - end.x) + (y - end.y) * (y - end.y) <= r * r; };
    const auto slot = [&](int x, int y) -> std::uint8_t& {
      return own[std::size_t(y - end.y + r) * std::size_t(side) + std::size_t(x - end.x + r)];
    };
    std::vector<std::pair<int, int>> queue{{end.x, end.y}};
    slot(end.x, end.y) = 1;
    for (std::size_t head = 0; head < queue.size(); ++head) {
      const auto [x, y] = queue[head];
      for (const auto& [dx, dy] : ring) {
        const int nx = x + dx, ny = y + dy;
        if (!disk(nx, ny) || slot(nx, ny) || !wall(nx, ny)) continue;
        slot(nx, ny) = 1;
        queue.emplace_back(nx, ny);
      }
    }
    double best = double(r) * r + 1;
    std::optional<std::pair<int, int>> target;
    for (int y = end.y - r; y <= end.y + r; ++y)
      for (int x = end.x - r; x <= end.x + r; ++x) {
        if (!disk(x, y) || slot(x, y) || !wall(x, y)) continue;
        const double vx = x - end.x, vy = y - end.y, distance2 = vx * vx + vy * vy;
        // Ahead of the end, within a wide cone.
        if (vx * end.dx + vy * end.dy < 0.2 * std::sqrt(distance2) || distance2 >= best) continue;
        best = distance2;
        target = {x, y};
      }
    if (!target) continue;
    // A bridge two pixels wide from the end to the target.
    const int steps = int(std::ceil(std::sqrt(best))) * 2 + 1;
    for (int k = 0; k <= steps; ++k) {
      const double t = double(k) / steps;
      const int bx = int(std::lround(end.x + (target->first - end.x) * t));
      const int by = int(std::lround(end.y + (target->second - end.y) * t));
      for (const auto& [dx, dy] : {std::pair{0, 0}, {1, 0}, {0, 1}})
        if (bx + dx >= 0 && by + dy >= 0 && bx + dx < d.width && by + dy < d.height)
          walls.state[std::size_t(by + dy) * std::size_t(d.width) + std::size_t(bx + dx)] |= PaintFillWalls::kClosed;
    }
  }
}
}  // namespace

PaintFillSample::PaintFillSample(PaintTileMap layer_tiles) : layer_tiles_(std::move(layer_tiles)) {}
PaintFillSample::PaintFillSample(std::shared_ptr<const PaintBackdrop> rendered) : rendered_(std::move(rendered)) {}

std::shared_ptr<const PaintFillSample::Tile> PaintFillSample::tile(PaintTileKey key) const {
  {
    const std::scoped_lock lock(mutex_);
    if (const auto found = tiles_.find(key); found != tiles_.end()) return found->second;
  }
  std::shared_ptr<Tile> out;
  if (rendered_) {
    if (const auto pixels = rendered_->tile(key)) {
      out = std::make_shared<Tile>(kPaintTilePixels);
      for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
        const PaintPixel p{(*pixels)[i * 4] / 65535.F, (*pixels)[i * 4 + 1] / 65535.F,
                           (*pixels)[i * 4 + 2] / 65535.F, (*pixels)[i * 4 + 3] / 65535.F};
        (*out)[i] = weighted(PaintTile::encode_rgba8(p, .5F));
      }
    }
  } else if (const auto found = layer_tiles_.find(key); found != layer_tiles_.end()) {
    const auto& source = *found->second;
    out = std::make_shared<Tile>(kPaintTilePixels);
    for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
      std::array<std::uint8_t, 4> straight{};
      if (source.format() == PaintPixelFormat::rgba8) std::copy_n(source.bytes().data() + i * 4, 4, straight.begin());
      else straight = PaintTile::encode_rgba8(source.pixel(i), .5F);
      (*out)[i] = weighted(straight);
    }
  }
  const std::scoped_lock lock(mutex_);
  return tiles_.try_emplace(key, std::move(out)).first->second;
}

std::array<std::uint8_t, 4> PaintFillSample::pixel(int x, int y) const {
  const PaintTileKey key{tile_coord(x), tile_coord(y)};
  const auto pixels = tile(key);
  if (!pixels) return {};
  return (*pixels)[std::size_t(y - key.y * S) * S + std::size_t(x - key.x * S)];
}

std::shared_ptr<const PaintFillWalls> paint_fill_walls(const PaintFillSample& sample, PixelRect d,
    std::array<std::uint8_t, 4> seed, const PaintFillOptions& options, std::stop_token stop) {
  check_pixel_selection_work(d, stop);
  auto walls = std::make_shared<PaintFillWalls>();
  walls->domain = d;
  walls->seed_color = seed;
  walls->tolerance = options.tolerance;
  walls->gap = options.contiguous ? std::max(0.0, options.gap) : 0.0;
  const auto width = std::size_t(d.width);
  auto& state = walls->state;
  state.assign(width * std::size_t(d.height), 0);
  const int threshold = int(std::lround(std::clamp(options.tolerance, 0.0, 1.0) * 255));
  const bool transparent_wall = difference(seed, {}) > threshold;
  const auto keys = keys_touching(d);
  std::vector<Box> wall_boxes(keys.size()), open_boxes(keys.size());
  parallel_work(keys.size(), keys.size() * kPaintTilePixels, [&](std::size_t t) {
    if (stop.stop_requested()) return;
    const auto key = keys[t];
    const auto pixels = sample.tile(key);
    const int x0 = std::max(key.x * S, d.x), x1 = std::min(key.x * S + S, d.x + d.width);
    constexpr std::uint8_t kBoth = PaintFillWalls::kWall | PaintFillWalls::kClosed;
    for (int y = std::max(key.y * S, d.y); y < std::min(key.y * S + S, d.y + d.height); ++y) {
      auto* out = state.data() + std::size_t(y - d.y) * width + std::size_t(x0 - d.x);
      if (!pixels) {
        std::fill_n(out, x1 - x0, transparent_wall ? kBoth : std::uint8_t{});
        (transparent_wall ? wall_boxes : open_boxes)[t].add(Box{x0 - d.x, y - d.y, x1 - 1 - d.x, y - d.y});
        continue;
      }
      const auto* in = pixels->data() + std::size_t(y - key.y * S) * S + std::size_t(x0 - key.x * S);
      int first_wall = -1, last_wall = -1, first_open = -1, last_open = -1;
      for (int i = 0; i < x1 - x0; ++i) {
        const auto& p = in[i];
        const int diff = std::max(std::max(std::abs(int(p[0]) - int(seed[0])), std::abs(int(p[1]) - int(seed[1]))),
                                  std::max(std::abs(int(p[2]) - int(seed[2])), std::abs(int(p[3]) - int(seed[3]))));
        if (diff > threshold) {
          out[i] = kBoth;
          if (first_wall < 0) first_wall = i;
          last_wall = i;
        } else {
          out[i] = 0;
          if (first_open < 0) first_open = i;
          last_open = i;
        }
      }
      if (first_wall >= 0) wall_boxes[t].add(Box{x0 - d.x + first_wall, y - d.y, x0 - d.x + last_wall, y - d.y});
      if (first_open >= 0) open_boxes[t].add(Box{x0 - d.x + first_open, y - d.y, x0 - d.x + last_open, y - d.y});
    }
  });
  if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
  Box wall_box, open_box;
  for (std::size_t t = 0; t < keys.size(); ++t) { wall_box.add(wall_boxes[t]); open_box.add(open_boxes[t]); }
  if (walls->gap >= 1 && !wall_box.empty() && !open_box.empty()) bridge_line_ends(*walls, wall_box, stop);
  label_open_runs(*walls, stop);
  return walls;
}

PaintFillRegion paint_fill_region(const PaintFillWalls& walls, int seed_x, int seed_y, const PaintFillOptions& options,
                                  bool outlines, std::stop_token stop) {
  const auto d = walls.domain;
  if (!d.contains(seed_x, seed_y)) return {};
  const int w = d.width, h = d.height;
  const auto& state = walls.state;
  const auto index = [&](int x, int y) { return std::size_t(y) * std::size_t(w) + std::size_t(x); };
  int sx = seed_x - d.x, sy = seed_y - d.y;
  if (state[index(sx, sy)] & PaintFillWalls::kWall) return {};
  // A click inside a closed band floods the open pixels nearest to it; a band
  // with no open pixel near it (a narrow shape) floods without closure.
  bool open = !(state[index(sx, sy)] & PaintFillWalls::kClosed);
  if (!open) {
    const int reach = int(std::ceil(walls.gap)) + 2, side = 2 * reach + 1;
    std::vector<std::uint8_t> seen(std::size_t(side) * std::size_t(side));
    std::vector<std::pair<int, int>> queue{{sx, sy}};
    seen[std::size_t(reach) * std::size_t(side) + std::size_t(reach)] = 1;
    for (std::size_t head = 0; head < queue.size() && !open; ++head) {
      const auto [x, y] = queue[head];
      if (!(state[index(x, y)] & PaintFillWalls::kClosed)) { sx = x; sy = y; open = true; break; }
      for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
        const int nx = x + dx, ny = y + dy, lx = nx - seed_x + d.x + reach, ly = ny - seed_y + d.y + reach;
        if (nx < 0 || ny < 0 || nx >= w || ny >= h || lx < 0 || ly < 0 || lx >= side || ly >= side) continue;
        auto& visited = seen[std::size_t(ly) * std::size_t(side) + std::size_t(lx)];
        if (visited || (state[index(nx, ny)] & PaintFillWalls::kWall)) continue;
        visited = 1;
        queue.emplace_back(nx, ny);
      }
    }
  }
  // Two distance races in chamfer units (5 per step, 7 per diagonal). First the
  // closed gap bands go to the nearer open side without crossing a line, then
  // each line is split at its center between the sides it separates. Nothing
  // crosses a line, so a fill never leaks into a closed shape behind one.
  const bool to_center = options.expand == PaintFillExpand::line_center;
  const int band_reach = open ? int(std::ceil(walls.gap)) : 0;  // a narrow-shape flood has no band
  const int wall_reach = to_center ? 64 : int(std::lround(std::max(0.0, options.expand_pixels)));
  const int margin = 2 * (band_reach + wall_reach) + 2;
  Box win;
  std::vector<std::uint8_t> mark;  // window-local part flags
  const auto local_of = [&](const Box& box, int x, int y) {
    return std::size_t(y - box.y0) * std::size_t(box.x1 - box.x0 + 1) + std::size_t(x - box.x0);
  };
  if (open) {
    // The seed's labelled area (or every open area) is the region: no flood.
    const auto row_begin = walls.runs.begin() + std::ptrdiff_t(walls.row_start[std::size_t(sy)]);
    const auto row_end = walls.runs.begin() + std::ptrdiff_t(walls.row_start[std::size_t(sy) + 1]);
    const auto run = std::ranges::upper_bound(row_begin, row_end, sx, {}, &PaintFillWalls::Run::x0) - 1;
    const auto label = run->label;
    Box flooded;
    if (options.contiguous) {
      const auto& b = walls.label_bounds[label];
      flooded = {b[0], b[1], b[2], b[3]};
    } else {
      for (const auto& b : walls.label_bounds) flooded.add(Box{b[0], b[1], b[2], b[3]});
    }
    win = flooded.grown(margin, w, h);
    mark.assign(std::size_t(win.x1 - win.x0 + 1) * std::size_t(win.y1 - win.y0 + 1), 0);
    for (int y = flooded.y0; y <= flooded.y1; ++y)
      for (auto r = walls.row_start[std::size_t(y)]; r < walls.row_start[std::size_t(y) + 1]; ++r) {
        const auto& span = walls.runs[r];
        if (options.contiguous && span.label != label) continue;
        std::fill_n(mark.begin() + std::ptrdiff_t(local_of(win, span.x0, y)), span.x1 - span.x0, kRegion);
      }
  } else {
    // Rare: a narrow shape the gap closing sealed. Flood its unclosed pixels.
    std::vector<std::uint8_t> full(state.size());
    Box flooded;
    const auto passable = [&](int x, int y) {
      return x >= 0 && y >= 0 && x < w && y < h && !full[index(x, y)] && !(state[index(x, y)] & PaintFillWalls::kWall);
    };
    std::vector<std::uint32_t> queue{std::uint32_t(index(sx, sy))};
    for (std::size_t head = 0; head < queue.size(); ++head) {
      if ((head & 1023) == 0 && stop.stop_requested()) throw std::runtime_error("Fill canceled");
      int x = int(queue[head] % std::uint32_t(w));
      const int y = int(queue[head] / std::uint32_t(w));
      if (!passable(x, y)) continue;
      while (passable(x - 1, y)) --x;
      flooded.add(x, y);
      bool above = false, below = false;
      for (; passable(x, y); ++x) {
        full[index(x, y)] = 1;
        const bool next_above = passable(x, y - 1), next_below = passable(x, y + 1);
        if (next_above && !above) queue.push_back(std::uint32_t(index(x, y - 1)));
        if (next_below && !below) queue.push_back(std::uint32_t(index(x, y + 1)));
        above = next_above;
        below = next_below;
      }
      flooded.add(x - 1, y);
    }
    if (flooded.empty()) return {};
    win = flooded.grown(margin, w, h);
    mark.assign(std::size_t(win.x1 - win.x0 + 1) * std::size_t(win.y1 - win.y0 + 1), 0);
    for (int y = flooded.y0; y <= flooded.y1; ++y)
      for (int x = flooded.x0; x <= flooded.x1; ++x)
        if (full[index(x, y)]) mark[local_of(win, x, y)] = kRegion;
  }
  const int ww = win.x1 - win.x0 + 1, wh = win.y1 - win.y0 + 1;
  const auto local = [&](int x, int y) { return local_of(win, x, y); };
  std::vector<std::uint16_t> distance(std::size_t(ww) * std::size_t(wh), std::numeric_limits<std::uint16_t>::max());
  std::vector<std::uint8_t> owner(distance.size(), none);
  std::vector<std::uint32_t> band_claims;
  // `contested(state)` says which pixels the race crosses; `side_of(state, mark)`
  // which sides the pixels next to them start. Only contested pixels and their
  // neighbors are visited; touched entries are reset afterwards.
  const auto race = [&](const auto& contested, const auto& side_of, int reach, std::uint8_t claim,
                        std::vector<std::uint32_t>* claimed) {
    if (reach <= 0) return;
    const int limit = reach * 5;
    std::vector<std::vector<std::uint32_t>> buckets(std::size_t(limit) + 1);
    std::vector<std::uint32_t> touched;
    for (int y = win.y0; y <= win.y1; ++y) {
      if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
      const auto* row = state.data() + index(0, y);
      for (int x = win.x0; x <= win.x1; ++x) {
        if (!contested(row[x])) continue;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const int nx = x + dx, ny = y + dy;
            if ((!dx && !dy) || nx < win.x0 || ny < win.y0 || nx > win.x1 || ny > win.y1) continue;
            const auto s = state[index(nx, ny)];
            if (contested(s)) continue;
            const auto n = local(nx, ny);
            if (owner[n] != none) continue;
            const auto side = side_of(s, mark[n]);
            if (side == none) continue;
            owner[n] = side;
            distance[n] = 0;
            buckets[0].push_back(std::uint32_t(n));
            touched.push_back(std::uint32_t(n));
          }
      }
    }
    for (int bucket = 0; bucket <= limit; ++bucket) {
      if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
      for (std::size_t k = 0; k < buckets[std::size_t(bucket)].size(); ++k) {
        const auto l = buckets[std::size_t(bucket)][k];
        if (distance[l] != bucket) continue;
        const int x = win.x0 + int(l % std::uint32_t(ww)), y = win.y0 + int(l / std::uint32_t(ww));
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const int nx = x + dx, ny = y + dy;
            if ((!dx && !dy) || nx < win.x0 || ny < win.y0 || nx > win.x1 || ny > win.y1 || !contested(state[index(nx, ny)])) continue;
            const auto n = local(nx, ny);
            const int next = bucket + (dx && dy ? 7 : 5);
            if (next > limit || next >= distance[n]) continue;
            if (distance[n] == std::numeric_limits<std::uint16_t>::max()) touched.push_back(std::uint32_t(n));
            distance[n] = std::uint16_t(next);
            owner[n] = owner[l];
            buckets[std::size_t(next)].push_back(std::uint32_t(n));
          }
      }
      buckets[std::size_t(bucket)] = {};
    }
    for (const auto l : touched) {
      const int x = win.x0 + int(l % std::uint32_t(ww)), y = win.y0 + int(l / std::uint32_t(ww));
      if (owner[l] == mine && contested(state[index(x, y)])) {
        mark[l] = claim;
        if (claimed) claimed->push_back(l);
      }
      owner[l] = none;
      distance[l] = std::numeric_limits<std::uint16_t>::max();
    }
  };
  constexpr auto kWall = PaintFillWalls::kWall, kClosed = PaintFillWalls::kClosed;
  race([](std::uint8_t s) { return (s & kClosed) && !(s & kWall); },
       [](std::uint8_t s, std::uint8_t m) -> std::uint8_t { return (s & kClosed) ? none : m == kRegion ? mine : other; },
       band_reach, kBandClaim, &band_claims);
  race([](std::uint8_t s) { return (s & kWall) != 0; },
       [](std::uint8_t, std::uint8_t m) -> std::uint8_t { return (m & PaintFillRegion::kCovered) ? mine : other; },
       wall_reach, kWallClaim, nullptr);
  PaintFillRegion out;
  out.bounds = {d.x + win.x0, d.y + win.y0, ww, wh};
  if (outlines) {
    std::vector<std::uint8_t> covered(mark.size()), closures(mark.size());
    for (std::size_t l = 0; l < mark.size(); ++l) covered[l] = (mark[l] & PaintFillRegion::kCovered) ? 255 : 0;
    // A virtual closure: band pixels of this region that meet another region.
    for (const auto l : band_claims) {
      const int x = win.x0 + int(l % std::uint32_t(ww)), y = win.y0 + int(l / std::uint32_t(ww));
      for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
        const int nx = x + dx, ny = y + dy;
        if (nx < win.x0 || ny < win.y0 || nx > win.x1 || ny > win.y1 || (state[index(nx, ny)] & kWall)) continue;
        if (!(mark[local(nx, ny)] & PaintFillRegion::kCovered)) { closures[l] = 255; break; }
      }
    }
    out.outline = outline_of(out.bounds, std::move(covered), stop);
    out.closures = outline_of(out.bounds, std::move(closures), stop);
  }
  out.parts = std::move(mark);
  return out;
}

PaintTileMap fill_paint_pixels(const PaintLayerIntent& layer, const PaintFillRegion& fill, const PaintPixel& color,
                               bool behind_lines, const PixelMask* selection, PaintFillTarget target,
                               std::stop_token stop) {
  const auto r = fill.bounds;
  const auto keys = keys_touching(r);
  const auto flat = PaintTile::encode_rgba8(color, .5F);
  std::vector<std::shared_ptr<PaintTile>> results(keys.size());
  parallel_work(keys.size(), keys.size() * kPaintTilePixels, [&](std::size_t t) {
    if (stop.stop_requested()) return;
    const auto key = keys[t];
    const auto found = layer.tiles.find(key);
    const PaintTile* base = found == layer.tiles.end() ? nullptr : found->second.get();
    std::shared_ptr<PaintTile> tile;
    int cx0 = S, cy0 = S, cx1 = -1, cy1 = -1;
    for (int y = std::max(key.y * S, r.y); y < std::min(key.y * S + S, r.y + r.height); ++y)
      for (int x = std::max(key.x * S, r.x); x < std::min(key.x * S + S, r.x + r.width); ++x) {
        const auto part = fill.at(x, y);
        float amount = (part & PaintFillRegion::kCovered) ? 1.F : 0.F;
        if (selection) amount *= selection->at(x, y) / 255.F;
        if (amount <= 0) continue;
        const auto i = std::size_t(y - key.y * S) * S + std::size_t(x - key.x * S);
        if (target != PaintFillTarget::any &&
            ((base ? base->pixel(i)[3] : 0.F) >= .5F) != (target == PaintFillTarget::painted)) continue;
        if (!tile) tile = base ? std::make_shared<PaintTile>(*base) : std::make_shared<PaintTile>(layer.format);
        const int lx = x - key.x * S, ly = y - key.y * S;
        cx0 = std::min(cx0, lx); cy0 = std::min(cy0, ly); cx1 = std::max(cx1, lx); cy1 = std::max(cy1, ly);
        const bool behind = behind_lines && (part & PaintFillRegion::kUnderLines);
        // Most filled pixels are empty or replaced by an opaque color: they take the flat color as is.
        if (amount >= 1 && (tile->transparent(i) || (!behind && color[3] >= 1))) {
          if (layer.format == PaintPixelFormat::rgba8) tile->set_rgba8(i, flat);
          else tile->set_pixel(i, color);
          continue;
        }
        const auto under = tile->pixel(i);
        PaintPixel out;
        for (std::size_t c = 0; c < 4; ++c) {
          const float source = color[c] * amount;
          out[c] = behind ? under[c] + source * (1 - under[3]) : source + under[c] * (1 - color[3] * amount);
        }
        // Fills are flat: rgba8 is rounded, not dithered, so one color stays one value.
        if (layer.format == PaintPixelFormat::rgba8) tile->set_rgba8(i, PaintTile::encode_rgba8(out, .5F));
        else tile->set_pixel(i, out);
      }
    if (!tile) return;
    tile->stamp_revision(base ? base->revision().id : 0, {cx0, cy0, cx1, cy1});
    results[t] = std::move(tile);
  });
  if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
  auto tiles = layer.tiles;
  for (std::size_t t = 0; t < keys.size(); ++t)
    if (results[t]) tiles[keys[t]] = std::move(results[t]);
  if (tiles.size() > kMaximumPaintTiles) throw std::runtime_error("The fill exceeds the Paint Layer tile limit");
  return tiles;
}

}  // namespace vecto::core
