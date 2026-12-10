#include "vecto/core/content_aware_fill.hpp"
#include "content_fill_heal.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <vector>

// Multi-scale patch-based completion (Wexler, Shechtman and Irani 2007): at each
// pyramid level, alternate a nearest-neighbour field search with voting the
// synthesized pixels from every overlapping source patch. The search is
// PatchMatch (Barnes et al. 2009) with Image Melding's rotations and per-patch
// gain and bias (Darabi et al. 2012), plus a coherence term that favours copying
// contiguous regions. Deterministic: rows are swept in parallel bands that read
// other bands' matches from the previous sweep, each band with its own seeded
// generator.
namespace vecto::core {
namespace {
constexpr int kBand = 8;  // rows per parallel band
constexpr int kMaximumPatchPixels = kMaximumContentFillPatch * kMaximumContentFillPatch;
constexpr std::array<std::array<int, 2>, 4> kNeighbours{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

void check(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Content-Aware Fill canceled");
}

// Patches compare in a perceptual (sRGB-encoded) premultiplied space.
float encode(float v) {
  v = std::max(v, 0.F);
  return v <= 0.0031308F ? 12.92F * v : 1.055F * std::pow(v, 1 / 2.4F) - 0.055F;
}
float decode(float v) {
  v = std::max(v, 0.F);
  return v <= 0.04045F ? v / 12.92F : std::pow((v + 0.055F) / 1.055F, 2.4F);
}

struct Rng final {
  std::uint64_t state;
  std::uint64_t next() noexcept {
    std::uint64_t z = state += 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
  }
  float signed_unit() noexcept { return float(next() >> 40) * (2.F / float(1ULL << 24)) - 1.F; }
  int below(int n) noexcept { return int((next() >> 33) % std::uint64_t(n)); }
};
std::uint64_t seed_of(std::uint64_t a, std::uint64_t b) noexcept { return Rng{a * 0x100000001B3ULL ^ (b + 0x632BE59BD9B4E019ULL)}.next(); }

struct Level final {
  int w{}, h{};
  std::vector<float> img;           // perceptual premultiplied RGBA
  std::vector<std::uint8_t> hole;   // 1: synthesized here
  std::vector<std::uint8_t> valid;  // 1: a source patch centred here lies in known pixels
  std::vector<int> sources;         // indices of valid centres
  std::vector<float> stats;         // source patch mean and deviation, 6 per pixel
  std::vector<std::uint8_t> target; // over the target box: the patch touches the hole
  int x0{}, y0{}, x1{}, y1{};       // target box, half-open: the hole dilated by the patch radius
  [[nodiscard]] const float* px(int x, int y) const noexcept { return &img[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4]; }
  [[nodiscard]] float* px(int x, int y) noexcept { return &img[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4]; }
  [[nodiscard]] bool valid_at(int x, int y) const noexcept { return x >= 0 && y >= 0 && x < w && y < h && valid[std::size_t(y) * std::size_t(w) + std::size_t(x)]; }
  [[nodiscard]] int tw() const noexcept { return x1 - x0; }
  [[nodiscard]] int th() const noexcept { return y1 - y0; }
  [[nodiscard]] bool is_target(int x, int y) const noexcept {
    return x >= x0 && y >= y0 && x < x1 && y < y1 && target[std::size_t(y - y0) * std::size_t(tw()) + std::size_t(x - x0)];
  }
};

struct Match final {
  int x{}, y{};  // source patch centre
  float angle{}, cost{std::numeric_limits<float>::infinity()};
  std::array<float, 3> gain{1, 1, 1}, bias{};
};
using Field = std::vector<Match>;  // over the target box

struct Settings final {
  int r{};             // patch radius
  int valid_r{};       // radius a source centre keeps clear of the hole and border
  float angle_range{};
  float gain_min{1}, gain_max{1}, bias_max{};
  float coherence{};
  [[nodiscard]] bool adapt() const noexcept { return gain_max > gain_min || bias_max > 0; }
};

// Integral of a per-pixel quantity, (w + 1) x (h + 1).
template <class Value>
std::vector<double> integral(int w, int h, Value&& value) {
  std::vector<double> sum(std::size_t(w + 1) * std::size_t(h + 1));
  for (int y = 0; y < h; ++y) {
    double row = 0;
    for (int x = 0; x < w; ++x) {
      row += value(x, y);
      sum[std::size_t(y + 1) * std::size_t(w + 1) + std::size_t(x + 1)] = sum[std::size_t(y) * std::size_t(w + 1) + std::size_t(x + 1)] + row;
    }
  }
  return sum;
}
double box(const std::vector<double>& sum, int w, int x0, int y0, int x1, int y1) {
  const auto at = [&](int x, int y) { return sum[std::size_t(y) * std::size_t(w + 1) + std::size_t(x)]; };
  return at(x1, y1) - at(x0, y1) - at(x1, y0) + at(x0, y0);
}

// Valid source centres, source statistics and the target box for a level.
void prepare(Level& level, const Settings& s) {
  const int w = level.w, h = level.h;
  const auto holes = integral(w, h, [&](int x, int y) { return double(level.hole[std::size_t(y) * std::size_t(w) + std::size_t(x)]); });
  level.valid.assign(std::size_t(w) * std::size_t(h), 0);
  level.sources.clear();
  const int v = s.valid_r;
  for (int y = v; y < h - v; ++y)
    for (int x = v; x < w - v; ++x)
      if (box(holes, w, x - v, y - v, x + v + 1, y + v + 1) == 0) {
        level.valid[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 1;
        level.sources.push_back(y * w + x);
      }
  if (s.adapt()) {
    level.stats.assign(std::size_t(w) * std::size_t(h) * 6, 0);
    const int r = s.r;
    const double n = double((2 * r + 1) * (2 * r + 1));
    for (int c = 0; c < 3; ++c) {
      const auto sum = integral(w, h, [&](int x, int y) { return double(level.px(x, y)[c]); });
      const auto sq = integral(w, h, [&](int x, int y) { const double p = level.px(x, y)[c]; return p * p; });
      for (const int index : level.sources) {
        const int x = index % w, y = index / w;
        const double mean = box(sum, w, x - r, y - r, x + r + 1, y + r + 1) / n;
        const double var = std::max(0.0, box(sq, w, x - r, y - r, x + r + 1, y + r + 1) / n - mean * mean);
        level.stats[std::size_t(index) * 6 + std::size_t(c)] = float(mean);
        level.stats[std::size_t(index) * 6 + 3 + std::size_t(c)] = float(std::sqrt(var));
      }
    }
  }
  int hx0 = w, hy0 = h, hx1 = -1, hy1 = -1;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      if (level.hole[std::size_t(y) * std::size_t(w) + std::size_t(x)]) {
        hx0 = std::min(hx0, x); hy0 = std::min(hy0, y); hx1 = std::max(hx1, x); hy1 = std::max(hy1, y);
      }
  level.x0 = std::max(0, hx0 - s.r); level.y0 = std::max(0, hy0 - s.r);
  level.x1 = std::min(w, hx1 + s.r + 1); level.y1 = std::min(h, hy1 + s.r + 1);
  level.target.assign(std::size_t(level.tw()) * std::size_t(level.th()), 0);
  for (int y = level.y0; y < level.y1; ++y)
    for (int x = level.x0; x < level.x1; ++x)
      level.target[std::size_t(y - level.y0) * std::size_t(level.tw()) + std::size_t(x - level.x0)] =
          box(holes, w, std::max(0, x - s.r), std::max(0, y - s.r), std::min(w, x + s.r + 1), std::min(h, y + s.r + 1)) > 0;
}

Level downsample(const Level& fine) {
  Level coarse;
  coarse.w = (fine.w + 1) / 2; coarse.h = (fine.h + 1) / 2;
  coarse.img.assign(std::size_t(coarse.w) * std::size_t(coarse.h) * 4, 0);
  coarse.hole.assign(std::size_t(coarse.w) * std::size_t(coarse.h), 0);
  for (int y = 0; y < coarse.h; ++y)
    for (int x = 0; x < coarse.w; ++x) {
      std::array<float, 4> sum{};
      int count = 0;
      std::uint8_t hole = 0;
      for (int dy = 0; dy < 2; ++dy)
        for (int dx = 0; dx < 2; ++dx) {
          const int fx = 2 * x + dx, fy = 2 * y + dy;
          if (fx >= fine.w || fy >= fine.h) continue;
          hole |= fine.hole[std::size_t(fy) * std::size_t(fine.w) + std::size_t(fx)];
          const float* p = fine.px(fx, fy);
          for (int c = 0; c < 4; ++c) sum[std::size_t(c)] += p[c];
          ++count;
        }
      coarse.hole[std::size_t(y) * std::size_t(coarse.w) + std::size_t(x)] = hole;
      for (int c = 0; c < 4; ++c) coarse.px(x, y)[c] = sum[std::size_t(c)] / float(count);
    }
  return coarse;
}

// Bilinear sample at pixel-centre coordinates; callers keep it inside the level.
void sample(const Level& level, float x, float y, float* out) noexcept {
  const int ix = std::clamp(int(std::floor(x)), 0, level.w - 2), iy = std::clamp(int(std::floor(y)), 0, level.h - 2);
  const float fx = std::clamp(x - float(ix), 0.F, 1.F), fy = std::clamp(y - float(iy), 0.F, 1.F);
  const float* a = level.px(ix, iy); const float* b = level.px(ix + 1, iy);
  const float* c = level.px(ix, iy + 1); const float* d = level.px(ix + 1, iy + 1);
  for (int k = 0; k < 4; ++k)
    out[k] = (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy;
}

// Source pixel at offset (dx, dy) from a source centre, rotated by the match angle.
struct Rotation final {
  float c{1}, s{};
  bool identity{true};
  explicit Rotation(float angle) noexcept : c(std::cos(angle)), s(std::sin(angle)), identity(angle == 0) {}
};
void source_pixel(const Level& level, int sx, int sy, const Rotation& rot, int dx, int dy, float* out) noexcept {
  if (rot.identity) {
    const float* p = level.px(sx + dx, sy + dy);
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
    return;
  }
  sample(level, float(sx) + rot.c * float(dx) - rot.s * float(dy), float(sy) + rot.s * float(dx) + rot.c * float(dy), out);
}

// The current target patch around a centre; pixels outside the level do not count.
struct Patch final {
  std::array<float, std::size_t(kMaximumPatchPixels) * 4> v{};
  std::array<std::uint8_t, kMaximumPatchPixels> in{};
  std::array<float, 3> mean{}, deviation{};
  int count{};
};
void extract(const Level& level, const Settings& s, int x, int y, Patch& patch) noexcept {
  const int d = 2 * s.r + 1;
  std::array<double, 3> sum{}, sq{};
  patch.count = 0;
  for (int dy = -s.r; dy <= s.r; ++dy)
    for (int dx = -s.r; dx <= s.r; ++dx) {
      const auto k = std::size_t((dy + s.r) * d + dx + s.r);
      const int px = x + dx, py = y + dy;
      patch.in[k] = px >= 0 && py >= 0 && px < level.w && py < level.h;
      if (!patch.in[k]) continue;
      const float* p = level.px(px, py);
      for (int c = 0; c < 4; ++c) patch.v[k * 4 + std::size_t(c)] = p[c];
      for (std::size_t c = 0; c < 3; ++c) { sum[c] += p[c]; sq[c] += double(p[c]) * p[c]; }
      ++patch.count;
    }
  for (std::size_t c = 0; c < 3; ++c) {
    const double mean = sum[c] / std::max(1, patch.count);
    patch.mean[c] = float(mean);
    patch.deviation[c] = float(std::sqrt(std::max(0.0, sq[c] / std::max(1, patch.count) - mean * mean)));
  }
}

// Gain and bias that best map the source patch onto the target, within limits.
void adapt(const Level& level, const Settings& s, const Patch& t, int sx, int sy, Match& m) noexcept {
  if (!s.adapt()) { m.gain = {1, 1, 1}; m.bias = {}; return; }
  const float* st = &level.stats[(std::size_t(sy) * std::size_t(level.w) + std::size_t(sx)) * 6];
  for (std::size_t c = 0; c < 3; ++c) {
    const float g = st[3 + c] > 1e-4F ? std::clamp(t.deviation[c] / st[3 + c], s.gain_min, s.gain_max) : 1.F;
    m.gain[c] = g;
    m.bias[c] = std::clamp(t.mean[c] - g * st[c], -s.bias_max, s.bias_max);
  }
}

// Mean squared difference per channel, or infinity once it exceeds `bound`.
float distance(const Level& level, const Settings& s, const Patch& t, const Match& m, float bound) noexcept {
  const int d = 2 * s.r + 1;
  const float limit = bound * float(t.count * 4);
  const Rotation rot(m.angle);
  float sum = 0;
  for (int dy = -s.r; dy <= s.r; ++dy) {
    for (int dx = -s.r; dx <= s.r; ++dx) {
      const auto k = std::size_t((dy + s.r) * d + dx + s.r);
      if (!t.in[k]) continue;
      float p[4];
      source_pixel(level, m.x, m.y, rot, dx, dy, p);
      for (std::size_t c = 0; c < 3; ++c) {
        const float e = m.gain[c] * p[c] + m.bias[c] - t.v[k * 4 + c];
        sum += e * e;
      }
      const float e = p[3] - t.v[k * 4 + 3];
      sum += e * e;
    }
    if (sum > limit) return std::numeric_limits<float>::infinity();
  }
  return sum / float(std::max(1, t.count * 4));
}

// Where neighbour match `n` at offset (ox, oy) predicts this centre's source.
std::array<int, 2> predicted(const Match& n, int ox, int oy) noexcept {
  const Rotation rot(n.angle);
  if (rot.identity) return {n.x + ox, n.y + oy};
  return {int(std::lround(float(n.x) + rot.c * float(ox) - rot.s * float(oy))),
          int(std::lround(float(n.y) + rot.s * float(ox) + rot.c * float(oy)))};
}

// One parallel PatchMatch sweep over the target box.
class Sweep final {
 public:
  Sweep(const Level& level, const Settings& s, Field& field) : level_(level), s_(s), field_(field), prev_(field) {}

  void run(bool forward, std::uint64_t seed, std::stop_token stop) {
    const int bands = (level_.th() + kBand - 1) / kBand;
    const std::size_t work = std::size_t(level_.tw()) * std::size_t(level_.th()) * std::size_t((2 * s_.r + 1) * (2 * s_.r + 1)) * 16;
    parallel_work(std::size_t(bands), work, [&](std::size_t band) {
      if (stop.stop_requested()) return;
      Rng rng{seed_of(seed, band)};
      Patch patch;
      const int b = forward ? int(band) : bands - 1 - int(band);
      const int row0 = level_.y0 + b * kBand, row1 = std::min(level_.y1, row0 + kBand);
      for (int i = 0; i < row1 - row0; ++i) {
        const int y = forward ? row0 + i : row1 - 1 - i;
        for (int j = 0; j < level_.tw(); ++j) {
          const int x = forward ? level_.x0 + j : level_.x1 - 1 - j;
          if (level_.is_target(x, y)) visit(x, y, row0, row1, forward ? 1 : -1, rng, patch);
        }
      }
    });
    check(stop);
  }

 private:
  // Matches in this band are current; other bands' come from the previous sweep.
  [[nodiscard]] const Match* neighbour(int x, int y, int row0, int row1) const noexcept {
    if (!level_.is_target(x, y)) return nullptr;
    const auto& source = y >= row0 && y < row1 ? field_ : prev_;
    return &source[std::size_t(y - level_.y0) * std::size_t(level_.tw()) + std::size_t(x - level_.x0)];
  }

  [[nodiscard]] float incoherence(int x, int y, int row0, int row1, int sx, int sy) const noexcept {
    if (s_.coherence <= 0) return 0;
    int total = 0, broken = 0;
    for (const auto [ox, oy] : kNeighbours) {
      const auto* n = neighbour(x - ox, y - oy, row0, row1);
      if (!n) continue;
      ++total;
      const auto [px, py] = predicted(*n, ox, oy);
      broken += px != sx || py != sy;
    }
    return total ? s_.coherence * float(broken) / float(total) : 0.F;
  }

  void consider(int x, int y, int row0, int row1, const Patch& patch, int sx, int sy, float angle, Match& best) const noexcept {
    if (!level_.valid_at(sx, sy)) return;
    if (sx == best.x && sy == best.y && angle == best.angle) return;
    const float penalty = incoherence(x, y, row0, row1, sx, sy);
    const float bound = best.cost - penalty;
    if (!(bound > 0)) return;
    Match candidate{sx, sy, angle, 0, {1, 1, 1}, {}};
    adapt(level_, s_, patch, sx, sy, candidate);
    const float cost = distance(level_, s_, patch, candidate, bound);
    if (cost + penalty < best.cost) { candidate.cost = cost + penalty; best = candidate; }
  }

  void visit(int x, int y, int row0, int row1, int step, Rng& rng, Patch& patch) {
    extract(level_, s_, x, y, patch);
    auto& slot = field_[std::size_t(y - level_.y0) * std::size_t(level_.tw()) + std::size_t(x - level_.x0)];
    Match best = slot;
    const std::array<std::array<int, 2>, 2> previous{{{step, 0}, {0, step}}};
    for (const auto [ox, oy] : previous) {
      if (const auto* n = neighbour(x - ox, y - oy, row0, row1)) {
        const auto [sx, sy] = predicted(*n, ox, oy);
        consider(x, y, row0, row1, patch, sx, sy, n->angle, best);
      }
    }
    const int reach = std::max(level_.w, level_.h);
    for (int radius = reach; radius >= 1; radius /= 2) {
      const int sx = best.x + int(std::lround(rng.signed_unit() * float(radius)));
      const int sy = best.y + int(std::lround(rng.signed_unit() * float(radius)));
      float angle = best.angle;
      if (s_.angle_range > 0)
        angle = std::clamp(angle + rng.signed_unit() * s_.angle_range * float(radius) / float(reach), -s_.angle_range, s_.angle_range);
      consider(x, y, row0, row1, patch, sx, sy, angle, best);
    }
    slot = best;
  }

  const Level& level_;
  const Settings& s_;
  Field& field_;
  const Field prev_;
};

// Rows of the target box in parallel; `task(x, y, match)` for each target centre.
template <class Task>
void for_each_target(const Level& level, Field& field, std::stop_token stop, Task&& task) {
  parallel_work(std::size_t(level.th()), std::size_t(level.tw()) * std::size_t(level.th()) * 64, [&](std::size_t row) {
    if (stop.stop_requested()) return;
    const int y = level.y0 + int(row);
    for (int x = level.x0; x < level.x1; ++x)
      if (level.is_target(x, y)) task(x, y, field[row * std::size_t(level.tw()) + std::size_t(x - level.x0)]);
  });
  check(stop);
}

// Recomputes match costs against the current target pixels.
void refresh(const Level& level, const Settings& s, Field& field, std::stop_token stop) {
  for_each_target(level, field, stop, [&](int x, int y, Match& m) {
    Patch patch;
    extract(level, s, x, y, patch);
    adapt(level, s, patch, m.x, m.y, m);
    m.cost = distance(level, s, patch, m, std::numeric_limits<float>::infinity());
  });
}

Match random_match(const Level& level, const Settings& s, Rng& rng) {
  const int index = level.sources[std::size_t(rng.below(int(level.sources.size())))];
  return {index % level.w, index / level.w, s.angle_range * rng.signed_unit(), std::numeric_limits<float>::infinity(), {1, 1, 1}, {}};
}

// Every hole pixel becomes the weighted mean of the source pixels that the
// overlapping target patches map onto it. Sources never contain hole pixels, so
// the image is updated in place.
void vote(Level& level, const Settings& s, const Field& field, std::stop_token stop) {
  std::vector<float> costs;
  for (std::size_t i = 0; i < field.size(); ++i)
    if (level.target[i] && std::isfinite(field[i].cost)) costs.push_back(field[i].cost);
  float sigma2 = 1e-6F;
  if (!costs.empty()) {
    auto at = costs.begin() + std::ptrdiff_t(costs.size() * 3 / 4);
    std::nth_element(costs.begin(), at, costs.end());
    sigma2 = std::max(*at, 1e-6F);
  }
  parallel_work(std::size_t(level.th()), std::size_t(level.tw()) * std::size_t(level.th()) * 64, [&](std::size_t row) {
    if (stop.stop_requested()) return;
    const int y = level.y0 + int(row);
    for (int x = level.x0; x < level.x1; ++x) {
      if (!level.hole[std::size_t(y) * std::size_t(level.w) + std::size_t(x)]) continue;
      std::array<float, 4> sum{};
      float weight = 0;
      for (int dy = -s.r; dy <= s.r; ++dy)
        for (int dx = -s.r; dx <= s.r; ++dx) {
          const int qx = x + dx, qy = y + dy;
          if (!level.is_target(qx, qy)) continue;
          const auto& m = field[std::size_t(qy - level.y0) * std::size_t(level.tw()) + std::size_t(qx - level.x0)];
          if (!std::isfinite(m.cost)) continue;
          const float w = std::exp(-m.cost / (2 * sigma2)) + 1e-12F;
          float p[4];
          source_pixel(level, m.x, m.y, Rotation(m.angle), -dx, -dy, p);
          for (std::size_t c = 0; c < 3; ++c) sum[c] += w * (m.gain[c] * p[c] + m.bias[c]);
          sum[3] += w * p[3];
          weight += w;
        }
      if (weight <= 0) continue;
      float* out = level.px(x, y);
      out[3] = std::clamp(sum[3] / weight, 0.F, 1.F);
      for (std::size_t c = 0; c < 3; ++c) out[c] = std::max(0.F, sum[c] / weight);
    }
  });
  check(stop);
}

// Coarsest start: hole pixels take the mean of already known neighbours, peeling
// inward one ring at a time.
void diffuse(Level& level) {
  std::vector<std::uint8_t> known(level.hole.size());
  for (std::size_t i = 0; i < known.size(); ++i) known[i] = !level.hole[i];
  for (bool pending = true; pending;) {
    pending = false;
    std::vector<std::pair<int, std::array<float, 4>>> ring;
    for (int y = 0; y < level.h; ++y)
      for (int x = 0; x < level.w; ++x) {
        const auto i = std::size_t(y) * std::size_t(level.w) + std::size_t(x);
        if (known[i]) continue;
        std::array<float, 4> sum{};
        int count = 0;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= level.w || ny >= level.h || !known[std::size_t(ny) * std::size_t(level.w) + std::size_t(nx)]) continue;
            for (int c = 0; c < 4; ++c) sum[std::size_t(c)] += level.px(nx, ny)[c];
            ++count;
          }
        if (count) {
          for (auto& v : sum) v /= float(count);
          ring.emplace_back(int(i), sum);
        } else pending = true;
      }
    if (ring.empty()) break;
    for (const auto& [i, value] : ring) {
      known[std::size_t(i)] = 1;
      std::copy(value.begin(), value.end(), level.img.begin() + std::ptrdiff_t(i) * 4);
    }
  }
}

// The finer level starts from the coarse result: hole pixels bilinearly
// upsampled, matches scaled up with their rotation.
Field upsample(const Level& coarse, const Field& coarse_field, Level& fine, const Settings& s, std::uint64_t seed) {
  for (int y = 0; y < fine.h; ++y)
    for (int x = 0; x < fine.w; ++x)
      if (fine.hole[std::size_t(y) * std::size_t(fine.w) + std::size_t(x)])
        sample(coarse, std::clamp((float(x) + .5F) / 2 - .5F, 0.F, float(coarse.w - 1)),
               std::clamp((float(y) + .5F) / 2 - .5F, 0.F, float(coarse.h - 1)), fine.px(x, y));
  Field field(std::size_t(fine.tw()) * std::size_t(fine.th()));
  Rng rng{seed};
  for (int y = fine.y0; y < fine.y1; ++y)
    for (int x = fine.x0; x < fine.x1; ++x) {
      if (!fine.is_target(x, y)) continue;
      auto& m = field[std::size_t(y - fine.y0) * std::size_t(fine.tw()) + std::size_t(x - fine.x0)];
      const int cx = std::clamp(x / 2, 0, coarse.w - 1), cy = std::clamp(y / 2, 0, coarse.h - 1);
      if (coarse.is_target(cx, cy)) {
        const auto& c = coarse_field[std::size_t(cy - coarse.y0) * std::size_t(coarse.tw()) + std::size_t(cx - coarse.x0)];
        const auto [px, py] = predicted({2 * c.x, 2 * c.y, c.angle}, x - 2 * cx, y - 2 * cy);
        if (fine.valid_at(px, py)) { m = {px, py, c.angle}; continue; }
      }
      m = random_match(fine, s, rng);
    }
  return field;
}

Settings settings_for(const ContentFillOptions& options) {
  Settings s;
  const int patch = std::clamp(options.patch_size | 1, kMinimumContentFillPatch, kMaximumContentFillPatch);
  s.r = patch / 2;
  constexpr float pi = std::numbers::pi_v<float>;
  constexpr std::array<float, 5> ranges{0, pi / 8, pi / 4, pi / 2, pi};
  s.angle_range = ranges[std::min<std::size_t>(std::size_t(options.rotation), ranges.size() - 1)];
  s.valid_r = s.angle_range > 0 ? int(std::ceil(float(s.r) * std::numbers::sqrt2_v<float>)) + 1 : s.r;
  if (options.color == ContentFillColor::normal) { s.gain_min = .85F; s.gain_max = 1.18F; s.bias_max = .08F; }
  else if (options.color == ContentFillColor::high) { s.gain_min = .6F; s.gain_max = 1.67F; s.bias_max = .25F; }
  // Per-channel mean squared error of a good match is roughly 1e-4..1e-2.
  s.coherence = float(std::clamp(options.structure, 0.0, 1.0)) * 4e-3F;
  return s;
}

// Full resolution in the comparison space, with the selection's pixels as the hole.
Level finest_level(const ContentFillImage& source, const PixelMask& hole) {
  Level level;
  level.w = source.rect.width; level.h = source.rect.height;
  level.img.resize(source.pixels.size() * 4);
  level.hole.resize(source.pixels.size());
  for (int y = 0; y < level.h; ++y)
    for (int x = 0; x < level.w; ++x) {
      const auto i = std::size_t(y) * std::size_t(level.w) + std::size_t(x);
      const auto& p = source.pixels[i];
      const float a = std::clamp(p[3], 0.F, 1.F);
      float* out = &level.img[i * 4];
      out[3] = a;
      for (std::size_t c = 0; c < 3; ++c) out[c] = a > 0 ? encode(p[c] / a) * a : 0.F;
      level.hole[i] = hole.at(source.rect.x + x, source.rect.y + y) > 0;
    }
  return level;
}

PixelRect intersect(PixelRect a, PixelRect b) noexcept {
  const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  const int x1 = std::min(a.x + a.width, b.x + b.width), y1 = std::min(a.y + a.height, b.y + b.height);
  return x1 > x0 && y1 > y0 ? PixelRect{x0, y0, x1 - x0, y1 - y0} : PixelRect{};
}
}  // namespace

PixelRect content_fill_window(const PixelMask& hole, PixelRect domain, int patch_size) {
  const auto bounds = intersect(hole.bounds(), domain);
  if (bounds.empty()) return {};
  for (int margin = std::max({128, 4 * patch_size, 2 * std::max(bounds.width, bounds.height)});; margin = margin * 3 / 4) {
    const auto window = intersect({bounds.x - margin, bounds.y - margin, bounds.width + 2 * margin, bounds.height + 2 * margin}, domain);
    if (std::size_t(window.width) * std::size_t(window.height) <= kMaximumContentFillPixels) return window;
    if (margin <= 2 * patch_size) return {};
  }
}

ContentFillImage content_aware_fill(const ContentFillImage& source, const PixelMask& hole, const ContentFillOptions& options,
                                    std::stop_token stop) {
  // Only rotated pieces need this solver: it resamples each candidate through its angle.
  if (options.rotation == ContentFillRotation::none) return content_fill_by_healing(source, hole, options, stop);
  const auto rect = source.rect;
  if (rect.empty() || source.pixels.size() != std::size_t(rect.width) * std::size_t(rect.height))
    throw std::runtime_error("Content-Aware Fill has no pixels to work on");
  const auto s = settings_for(options);
  std::vector<Level> levels;
  levels.push_back(finest_level(source, hole));
  if (std::ranges::none_of(levels.front().hole, [](std::uint8_t h) { return h != 0; })) return source;
  prepare(levels.front(), s);
  if (levels.front().sources.empty()) throw std::runtime_error("Content-Aware Fill needs more unselected pixels around the selection");
  check(stop);

  // Coarsen until the hole is a few patches wide, keeping enough to copy from.
  const int patch = 2 * s.r + 1;
  for (;;) {
    const auto& fine = levels.back();
    const int extent = std::max(fine.x1 - fine.x0, fine.y1 - fine.y0);
    if (extent <= 3 * patch || std::min(fine.w, fine.h) < 8 * patch) break;
    auto coarse = downsample(fine);
    prepare(coarse, s);
    if (coarse.sources.size() < 64) break;
    levels.push_back(std::move(coarse));
    check(stop);
  }

  const std::uint64_t seed = 0x5EED0F11C0FFEEULL;
  Field field;
  for (int l = int(levels.size()) - 1; l >= 0; --l) {
    auto& level = levels[std::size_t(l)];
    const bool coarsest = l == int(levels.size()) - 1;
    if (coarsest) {
      diffuse(level);
      field.assign(std::size_t(level.tw()) * std::size_t(level.th()), {});
      Rng rng{seed_of(seed, std::uint64_t(l))};
      for (std::size_t i = 0; i < field.size(); ++i)
        if (level.target[i]) field[i] = random_match(level, s, rng);
    } else {
      field = upsample(levels[std::size_t(l + 1)], field, level, s, seed_of(seed, std::uint64_t(l)));
    }
    const int passes = coarsest ? 10 : l == 0 ? 3 : 5;
    for (int pass = 0; pass < passes; ++pass) {
      refresh(level, s, field, stop);
      const int sweeps = pass == 0 ? (coarsest ? 6 : 3) : 2;
      for (int sweep = 0; sweep < sweeps; ++sweep)
        Sweep(level, s, field).run(sweep % 2 == 0, seed_of(seed, std::uint64_t(((l * 64 + pass) * 16) + sweep + 1)), stop);
      vote(level, s, field, stop);
    }
    if (l > 0) levels[std::size_t(l)].stats.clear();
  }

  const auto& base = levels.front();
  ContentFillImage result{rect, source.pixels};
  for (std::size_t i = 0; i < result.pixels.size(); ++i) {
    if (!base.hole[i]) continue;
    const float* p = &base.img[i * 4];
    const float a = std::clamp(p[3], 0.F, 1.F);
    auto& out = result.pixels[i];
    out[3] = a;
    for (std::size_t c = 0; c < 3; ++c) out[c] = a > 0 ? decode(p[c] / a) * a : 0.F;
  }
  return result;
}

}  // namespace vecto::core
