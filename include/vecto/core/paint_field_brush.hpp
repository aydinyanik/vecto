#pragma once

#include "vecto/core/paint_field.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <unordered_map>

namespace vecto::core {

// Paint/Erase add or remove influence; Blur averages; Grab moves values with the
// pointer; Inflate spreads high values outward and Pinch (its subtract mode)
// pulls them inward.
enum class PaintFieldBrushMode : std::uint8_t { paint, erase, blur, grab, inflate, pinch };

// One dab of a stroke. The center is Field-local; the radius is in world units
// and `to_world` is the Field's local-to-world linear part, so the brush is a
// true circle on screen even when the Field is stretched. Pressure is applied.
struct PaintFieldDab final {
  Point center;
  double radius{24.0};
  double hardness{0.5};
  double strength{1.0}; // Per-stroke cap for Paint/Erase; effect amount for other modes.
  double flow{1.0};     // Fraction of the remaining effect each dab deposits.
  std::array<double, 4> to_world{1.0, 0.0, 0.0, 1.0}; // a, b, c, d
};

// Reconstruction tolerance for merging tiles (about 1/1000 of full influence).
inline constexpr double kPaintFieldMergeTolerance = 1.0 / 1024.0;

// Smallest local radius of a world-space circle under the dab's linear map.
[[nodiscard]] inline double paint_field_dab_minor_radius(const PaintFieldDab& dab) noexcept {
  const auto [a, b, c, d] = dab.to_world;
  const double t = a * a + b * b + c * c + d * d, det = a * d - b * c;
  const double largest = std::sqrt(std::max(0.0, (t + std::sqrt(std::max(0.0, t * t - 4.0 * det * det))) / 2.0));
  return dab.radius / std::max(largest, 1e-12);
}

// Detail follows the brush: about eight cells across its smallest local radius,
// never finer than `finest_cell` local units.
[[nodiscard]] inline std::int32_t paint_field_level_for_radius(double radius, double finest_cell) noexcept {
  const auto from_radius = static_cast<std::int32_t>(std::floor(std::log2(std::max(radius / 8.0, 1e-9))));
  const auto finest = static_cast<std::int32_t>(std::ceil(std::log2(std::max(finest_cell, 1e-9))));
  return std::clamp(std::max(from_radius, finest), kPaintFieldMinLevel, kPaintFieldMaxLevel);
}

// A stroke edits `grid` relative to the grid captured when it began. Paint and
// Erase accumulate per-stroke coverage by Flow and apply it up to Strength, so
// overlapping dabs in one stroke never exceed the Strength cap.
class PaintFieldBrushStroke final {
 public:
  PaintFieldBrushStroke(PaintFieldGrid grid, PaintFieldBrushMode mode, double finest_cell)
      : base_(grid), grid_(std::move(grid)), mode_(mode), finest_cell_(finest_cell) {}

  [[nodiscard]] const PaintFieldGrid& grid() const noexcept { return grid_; }
  [[nodiscard]] PaintFieldBrushMode mode() const noexcept { return mode_; }
  [[nodiscard]] bool truncated() const noexcept { return truncated_; }

  // Paint, Erase, Blur, Inflate and Pinch.
  void dab(const PaintFieldDab& dab) {
    if (mode_ == PaintFieldBrushMode::grab || !valid(dab)) return;
    if (mode_ == PaintFieldBrushMode::inflate || mode_ == PaintFieldBrushMode::pinch) { offset(dab); return; }
    const auto map = Map::of(dab);
    const auto level = paint_field_level_for_radius(paint_field_dab_minor_radius(dab), finest_cell_);
    const bool neighborhood = mode_ == PaintFieldBrushMode::blur;
    const PaintFieldGrid before = neighborhood ? grid_ : PaintFieldGrid{};
    // Neighborhood samples on world-space rings at 30%, 60% and 90% of the
    // radius, so the effect spans the brush rather than the grid resolution.
    std::array<Point, 24> kernel{};
    static constexpr std::array<double, 3> kRingWeights{1.0, 0.8, 0.55};
    for (int i = 0; i < 24; ++i) {
      const int ring = i / 8;
      const double angle = (i % 8) * 0.785398163397448 + ring * 0.261799387799332;
      const double distance = dab.radius * 0.3 * (ring + 1);
      kernel[static_cast<std::size_t>(i)] = map.local({std::cos(angle) * distance, std::sin(angle) * distance});
    }
    for (const auto tile_level : levels_through(level))
      visit(tile_level, map.box(dab.center, dab.radius), tile_level == level,
            [&](Touched& touched, std::size_t index, Point position, double value) {
        const double f = paint_field_falloff(map.world_distance(position, dab.center), dab.radius, dab.hardness);
        if (f <= 0.0) return value;
        if (neighborhood) {
          const double center = sample_paint_field_grid(before, position);
          double mean = 2.0 * center, weight = 2.0;
          for (std::size_t i = 0; i < kernel.size(); ++i) {
            const double sample = sample_paint_field_grid(before, {position.x + kernel[i].x, position.y + kernel[i].y});
            const double w = kRingWeights[i / 8];
            mean += w * sample; weight += w;
          }
          return value + (mean / weight - value) * std::clamp(f * dab.flow * dab.strength, 0.0, 1.0);
        }
        auto& coverage = touched.coverage[index];
        coverage = static_cast<float>(coverage + std::clamp(f * dab.flow, 0.0, 1.0) * (1.0 - coverage));
        const double base = touched.base[index] / 65535.0;
        const double amount = std::clamp(dab.strength, 0.0, 1.0) * coverage;
        const double next = mode_ == PaintFieldBrushMode::paint ? base + (1.0 - base) * amount : base * (1.0 - amount);
        // Coverage only grows, so the stroke stays monotonic against its base.
        return mode_ == PaintFieldBrushMode::paint ? std::max(value, next) : std::min(value, next);
      });
  }

  // Grab is a forward warp, like Liquify: each pointer step from `dab.center`
  // to `current` pushes a per-stroke displacement map along the movement with
  // the brush falloff, so paint stretches and stays connected. Values are
  // always looked up once from the stroke's starting grid through that map, so
  // they never smear; only the smooth displacement map is updated incrementally.
  void grab(const PaintFieldDab& dab, Point current) {
    if (mode_ != PaintFieldBrushMode::grab || !valid(dab) || !std::isfinite(current.x) || !std::isfinite(current.y)) return;
    const auto map = Map::of(dab);
    const double minor = paint_field_dab_minor_radius(dab);
    const auto level = paint_field_level_for_radius(minor, finest_cell_);
    if (!warp_level_) warp_level_ = level;
    const double cell = paint_field_cell_size(*warp_level_);
    const double strength = std::clamp(dab.strength, 0.0, 1.0);
    const double length = std::hypot(current.x - dab.center.x, current.y - dab.center.y);
    const int steps = std::clamp(static_cast<int>(std::ceil(length / (minor * 0.2))), 1, 512);
    for (int step = 0; step < steps; ++step) {
      const double t0 = double(step) / steps, t1 = double(step + 1) / steps;
      const Point to{dab.center.x + (current.x - dab.center.x) * t1, dab.center.y + (current.y - dab.center.y) * t1};
      const Point move{(current.x - dab.center.x) * (t1 - t0), (current.y - dab.center.y) * (t1 - t0)};
      const auto box = map.box(to, dab.radius);
      const auto k0 = static_cast<std::int64_t>(std::floor(box.x0 / cell)), k1 = static_cast<std::int64_t>(std::ceil(box.x1 / cell));
      const auto l0 = static_cast<std::int64_t>(std::floor(box.y0 / cell)), l1 = static_cast<std::int64_t>(std::ceil(box.y1 / cell));
      // D_new(p) = D_old(p - move * w(p)) - move * w(p), from the pre-step map.
      std::vector<std::pair<std::pair<std::int64_t, std::int64_t>, Point>> updated;
      for (auto l = l0; l <= l1; ++l) for (auto k = k0; k <= k1; ++k) {
        const Point position{k * cell, l * cell};
        const double w = strength * paint_field_falloff(map.world_distance(position, to), dab.radius, dab.hardness);
        if (w <= 0.0) continue;
        const auto old = warp_at({position.x - move.x * w, position.y - move.y * w});
        updated.push_back({{k, l}, {old.x - move.x * w, old.y - move.y * w}});
      }
      for (const auto& [key, value] : updated) warp_[key] = value;
      // Only samples inside this step's footprint changed their source.
      for (const auto tile_level : levels_through(level))
        visit(tile_level, box, tile_level == level, [&](Touched&, std::size_t, Point position, double value) {
          if (map.world_distance(position, to) >= dab.radius + cell) return value;
          const auto d = warp_at(position);
          return sample_paint_field_grid(base_, {position.x + d.x, position.y + d.y});
        });
    }
  }

  // Inflate/Pinch move the painted shape's edges along its normals: the
  // direction of the alpha gradient, taken over a wide baseline so it exists
  // beyond soft edges. Each dab accumulates an offset amount under the brush;
  // every sample is then remapped along the normal from the stroke's base, so
  // values keep their profile and the shape may grow past the brush circle.
  void offset(const PaintFieldDab& dab) {
    const auto map = Map::of(dab);
    const double minor = paint_field_dab_minor_radius(dab);
    const auto level = paint_field_level_for_radius(minor, finest_cell_);
    if (!offset_level_) {
      offset_level_ = level;
      normal_step_ = minor * 0.35;
    }
    const double sign = mode_ == PaintFieldBrushMode::inflate ? 1.0 : -1.0;
    const double amount = minor * 0.08 * std::clamp(dab.strength * dab.flow, 0.0, 1.0);
    const double cell = paint_field_cell_size(*offset_level_);
    const auto box = map.box(dab.center, dab.radius);
    const auto k0 = static_cast<std::int64_t>(std::floor(box.x0 / cell)), k1 = static_cast<std::int64_t>(std::ceil(box.x1 / cell));
    const auto l0 = static_cast<std::int64_t>(std::floor(box.y0 / cell)), l1 = static_cast<std::int64_t>(std::ceil(box.y1 / cell));
    for (auto l = l0; l <= l1; ++l) for (auto k = k0; k <= k1; ++k) {
      const Point position{k * cell, l * cell};
      const double f = paint_field_falloff(map.world_distance(position, dab.center), dab.radius, dab.hardness);
      if (f <= 0.0) continue;
      auto& value = offsets_[{k, l}];
      value += sign * f * amount;
      max_offset_ = std::max(max_offset_, std::abs(value));
    }
    // Remap every sample the offsets can reach, from the stroke's base.
    auto reach = box;
    reach.x0 -= max_offset_ + normal_step_; reach.y0 -= max_offset_ + normal_step_;
    reach.x1 += max_offset_ + normal_step_; reach.y1 += max_offset_ + normal_step_;
    offset_box_ = offset_box_ ? united(*offset_box_, reach) : reach;
    for (const auto tile_level : levels_through(level))
      visit(tile_level, *offset_box_, tile_level == level, [&](Touched&, std::size_t, Point position, double) {
        return sample_paint_field_grid(offset_base_ ? *offset_base_ : base_, displaced(position));
      });
    // Normals only reach about one baseline from an edge; re-base so growth
    // continues instead of stalling there.
    if (max_offset_ > normal_step_ * 0.5) {
      offset_base_ = grid_;
      offsets_.clear();
      max_offset_ = 0.0;
      offset_box_.reset();
    }
  }

  // Adaptive simplification: uniform tiles drop their samples, tiles a coarser
  // level reproduces are removed, and four siblings merge into their parent
  // whenever the parent reproduces them within tolerance.
  void simplify(double tolerance = kPaintFieldMergeTolerance) {
    std::set<PaintFieldTileKey> candidates;
    for (const auto& [key, state] : touched_) candidates.insert(key);
    simplify_tiles(std::move(candidates), tolerance);
  }
  // The same simplification for tiles written outside a dab, such as a Paint
  // Brush stroke's raster written back into the grid.
  void simplify_tiles(std::set<PaintFieldTileKey> candidates, double tolerance = kPaintFieldMergeTolerance) {
    for (auto level = kPaintFieldMinLevel; level <= kPaintFieldMaxLevel && !candidates.empty(); ++level) {
      std::set<PaintFieldTileKey> parents;
      for (auto it = candidates.begin(); it != candidates.end();) {
        if (it->level != level) { ++it; continue; }
        const auto key = *it;
        it = candidates.erase(it);
        if (!grid_.find(key)) continue;
        if (reproduced_by_coarser(key, tolerance)) { grid_.erase(key); continue; }
        make_uniform_if_flat(key);
        if (key.level < kPaintFieldMaxLevel) parents.insert({key.level + 1, static_cast<std::int32_t>(paint_field_floor_div(key.x, 2)),
                                                              static_cast<std::int32_t>(paint_field_floor_div(key.y, 2))});
      }
      for (const auto& parent : parents) if (merge_into(parent, tolerance)) candidates.insert(parent);
    }
  }

 private:
  struct Touched final {
    PaintFieldTile base{};
    std::array<float, kPaintFieldTileSamples * kPaintFieldTileSamples> coverage{};
  };
  struct Box final { double x0, y0, x1, y1; };
  static Box united(Box a, Box b) noexcept {
    return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
  }
  // Local <-> world linear maps for a dab.
  struct Map final {
    double a, b, c, d, ia, ib, ic, id;
    static Map of(const PaintFieldDab& dab) noexcept {
      const auto [a, b, c, d] = dab.to_world;
      const double det = a * d - b * c;
      return {a, b, c, d, d / det, -b / det, -c / det, a / det};
    }
    [[nodiscard]] double world_distance(Point p, Point q) const noexcept {
      const double dx = p.x - q.x, dy = p.y - q.y;
      return std::hypot(a * dx + c * dy, b * dx + d * dy);
    }
    [[nodiscard]] Point local(Point world_offset) const noexcept {
      return {ia * world_offset.x + ic * world_offset.y, ib * world_offset.x + id * world_offset.y};
    }
    // Local bounds of a world circle around a local center.
    [[nodiscard]] Box box(Point center, double radius) const noexcept {
      const double ex = radius * std::hypot(ia, ic), ey = radius * std::hypot(ib, id);
      return {center.x - ex, center.y - ey, center.x + ex, center.y + ey};
    }
  };

  [[nodiscard]] Point warp_at(Point position) const noexcept {
    const double cell = paint_field_cell_size(*warp_level_);
    const double u = position.x / cell, v = position.y / cell;
    const auto k = static_cast<std::int64_t>(std::floor(u)), l = static_cast<std::int64_t>(std::floor(v));
    const double fx = u - k, fy = v - l;
    const auto at = [&](std::int64_t x, std::int64_t y) {
      const auto found = warp_.find({x, y});
      return found == warp_.end() ? Point{} : found->second;
    };
    const auto a = at(k, l), b = at(k + 1, l), c = at(k, l + 1), d = at(k + 1, l + 1);
    return {(a.x * (1 - fx) + b.x * fx) * (1 - fy) + (c.x * (1 - fx) + d.x * fx) * fy,
            (a.y * (1 - fx) + b.y * fx) * (1 - fy) + (c.y * (1 - fx) + d.y * fx) * fy};
  }

  [[nodiscard]] double offset_at(Point position) const noexcept {
    const double cell = paint_field_cell_size(*offset_level_);
    const double u = position.x / cell, v = position.y / cell;
    const auto k = static_cast<std::int64_t>(std::floor(u)), l = static_cast<std::int64_t>(std::floor(v));
    const double fx = u - k, fy = v - l;
    const auto at = [&](std::int64_t x, std::int64_t y) {
      const auto found = offsets_.find({x, y});
      return found == offsets_.end() ? 0.0 : found->second;
    };
    return (at(k, l) * (1 - fx) + at(k + 1, l) * fx) * (1 - fy) + (at(k, l + 1) * (1 - fx) + at(k + 1, l + 1) * fx) * fy;
  }

  // Outward normal of the painted shape (toward lower values), or zero where flat.
  [[nodiscard]] Point outward_normal(const PaintFieldGrid& grid, Point position) const noexcept {
    const double h = normal_step_;
    const double gx = sample_paint_field_grid(grid, {position.x + h, position.y}) - sample_paint_field_grid(grid, {position.x - h, position.y});
    const double gy = sample_paint_field_grid(grid, {position.x, position.y + h}) - sample_paint_field_grid(grid, {position.x, position.y - h});
    const double length = std::hypot(gx, gy);
    return length > 1e-4 ? Point{-gx / length, -gy / length} : Point{};
  }

  // Source of `position` when points move by normal * offset: solve
  // q + n(q) * o(q) = position by fixed-point iteration.
  [[nodiscard]] Point displaced(Point position) const noexcept {
    const auto& grid = offset_base_ ? *offset_base_ : base_;
    Point source = position;
    for (int i = 0; i < 6; ++i) {
      const double o = offset_at(source);
      if (o == 0.0) break;
      const auto n = outward_normal(grid, source);
      source = {position.x - n.x * o, position.y - n.y * o};
    }
    return source;
  }

  static bool valid(const PaintFieldDab& dab) noexcept {
    const auto [a, b, c, d] = dab.to_world;
    return dab.radius > 0.0 && std::isfinite(dab.center.x) && std::isfinite(dab.center.y) &&
        std::abs(a * d - b * c) > 1e-12;
  }

  // The brush level, plus finer levels already present so their detail is
  // never hidden behind a coarser update.
  std::vector<std::int32_t> levels_through(std::int32_t level) const {
    std::vector<std::int32_t> levels;
    for (const auto existing : grid_.levels()) if (existing < level) levels.push_back(existing);
    levels.push_back(level);
    return levels;
  }

  static Point sample_position(const PaintFieldTileKey& key, int sx, int sy) noexcept {
    const double cell = paint_field_cell_size(key.level);
    return {(double(key.x) * kPaintFieldTileCells + sx) * cell, (double(key.y) * kPaintFieldTileCells + sy) * cell};
  }

  // A new tile starts from what the grid showed there, so refinement is invisible.
  static PaintFieldTile resampled(const PaintFieldGrid& grid, const PaintFieldTileKey& key) {
    PaintFieldTile tile{};
    if (grid.empty()) return tile;
    for (int sy = 0; sy < kPaintFieldTileSamples; ++sy) for (int sx = 0; sx < kPaintFieldTileSamples; ++sx)
      tile[static_cast<std::size_t>(sy * kPaintFieldTileSamples + sx)] =
          paint_field_quantize(sample_paint_field_grid(grid, sample_position(key, sx, sy)));
    return tile;
  }

  bool shows_paint(const PaintFieldTileKey& key) const noexcept {
    const double extent = paint_field_tile_extent(key.level);
    for (const auto [fx, fy] : std::array<std::array<double, 2>, 5>{{{.5, .5}, {0, 0}, {1, 0}, {0, 1}, {1, 1}}})
      if (sample_paint_field_grid(grid_, {(key.x + fx) * extent, (key.y + fy) * extent}) > 0.0) return true;
    return std::ranges::any_of(grid_.levels(), [&](std::int32_t level) { return level > key.level; });
  }

  // Visit every corner sample at `level` inside `box`; `update` returns the new
  // value. Missing tiles are created at the brush level where the mode can
  // produce paint there.
  template <class Update>
  void visit(std::int32_t level, Box box, bool create, Update&& update) {
    const double cell = paint_field_cell_size(level);
    const auto k0 = static_cast<std::int64_t>(std::floor(box.x0 / cell)), k1 = static_cast<std::int64_t>(std::ceil(box.x1 / cell));
    const auto l0 = static_cast<std::int64_t>(std::floor(box.y0 / cell)), l1 = static_cast<std::int64_t>(std::ceil(box.y1 / cell));
    const auto tx0 = paint_field_floor_div(k0 - 1, kPaintFieldTileCells), tx1 = paint_field_floor_div(k1, kPaintFieldTileCells);
    const auto ty0 = paint_field_floor_div(l0 - 1, kPaintFieldTileCells), ty1 = paint_field_floor_div(l1, kPaintFieldTileCells);
    const bool creates_paint = mode_ == PaintFieldBrushMode::paint || mode_ == PaintFieldBrushMode::grab ||
        mode_ == PaintFieldBrushMode::inflate;
    for (auto ty = ty0; ty <= ty1; ++ty) for (auto tx = tx0; tx <= tx1; ++tx) {
      const PaintFieldTileKey key{level, static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)};
      const auto sx0 = std::max<std::int64_t>(0, k0 - tx * kPaintFieldTileCells);
      const auto sx1 = std::min<std::int64_t>(kPaintFieldTileCells, k1 - tx * kPaintFieldTileCells);
      const auto sy0 = std::max<std::int64_t>(0, l0 - ty * kPaintFieldTileCells);
      const auto sy1 = std::min<std::int64_t>(kPaintFieldTileCells, l1 - ty * kPaintFieldTileCells);
      if (sx0 > sx1 || sy0 > sy1) continue;
      if (!grid_.find(key) && (!create || (!creates_paint && !shows_paint(key)))) continue;
      auto* tile = grid_.write(key, [&] { return resampled(grid_, key); });
      if (!tile) { truncated_ = true; continue; }
      auto touched = touched_.find(key);
      if (touched == touched_.end()) {
        Touched state;
        if (const auto* node = base_.find(key)) {
          for (int i = 0; i < kPaintFieldTileSamples * kPaintFieldTileSamples; ++i)
            state.base[static_cast<std::size_t>(i)] = paint_field_quantize(node->at(i % kPaintFieldTileSamples, i / kPaintFieldTileSamples));
        } else state.base = resampled(base_, key);
        touched = touched_.emplace(key, state).first;
      }
      for (auto sy = sy0; sy <= sy1; ++sy) for (auto sx = sx0; sx <= sx1; ++sx) {
        const auto index = static_cast<std::size_t>(sy * kPaintFieldTileSamples + sx);
        (*tile)[index] = paint_field_quantize(update(touched->second, index, sample_position(key, int(sx), int(sy)),
                                                     (*tile)[index] / 65535.0));
      }
    }
  }

  bool reproduced_by_coarser(const PaintFieldTileKey& key, double tolerance) const {
    const auto* node = grid_.find(key);
    for (int sy = 0; sy < kPaintFieldTileSamples; ++sy) for (int sx = 0; sx < kPaintFieldTileSamples; ++sx)
      if (std::abs(node->at(sx, sy) - sample_paint_field_grid(grid_, sample_position(key, sx, sy), key.level)) > tolerance)
        return false;
    return true;
  }

  void make_uniform_if_flat(const PaintFieldTileKey& key) {
    const auto* node = grid_.find(key);
    if (!node->samples) return;
    const auto first = node->samples->front();
    if (std::ranges::all_of(*node->samples, [&](std::uint16_t value) { return value == first; }))
      (void)grid_.set_uniform(key, first);
  }

  // Replace the four children of `parent` with the parent when its own samples
  // (taken from what is shown now) reproduce the children's area within tolerance.
  bool merge_into(const PaintFieldTileKey& parent, double tolerance) {
    std::vector<PaintFieldTileKey> children;
    for (int cy = 0; cy < 2; ++cy) for (int cx = 0; cx < 2; ++cx) {
      const PaintFieldTileKey child{parent.level - 1, parent.x * 2 + cx, parent.y * 2 + cy};
      if (grid_.find(child)) children.push_back(child);
    }
    if (children.empty()) return false;
    PaintFieldTile samples{};
    for (int sy = 0; sy < kPaintFieldTileSamples; ++sy) for (int sx = 0; sx < kPaintFieldTileSamples; ++sx)
      samples[static_cast<std::size_t>(sy * kPaintFieldTileSamples + sx)] =
          paint_field_quantize(sample_paint_field_grid(grid_, sample_position(parent, sx, sy)));
    const PaintFieldNode candidate{std::make_shared<PaintFieldTile>(samples)};
    const double cell = paint_field_cell_size(parent.level - 1);
    const double origin_x = parent.x * paint_field_tile_extent(parent.level);
    const double origin_y = parent.y * paint_field_tile_extent(parent.level);
    for (int j = 0; j <= 2 * kPaintFieldTileCells; ++j) for (int i = 0; i <= 2 * kPaintFieldTileCells; ++i) {
      const double u = i * 0.5, v = j * 0.5;
      const int pi = std::min(static_cast<int>(u), kPaintFieldTileCells - 1), pj = std::min(static_cast<int>(v), kPaintFieldTileCells - 1);
      const double fx = u - pi, fy = v - pj;
      const double coarse = (candidate.at(pi, pj) * (1 - fx) + candidate.at(pi + 1, pj) * fx) * (1 - fy) +
          (candidate.at(pi, pj + 1) * (1 - fx) + candidate.at(pi + 1, pj + 1) * fx) * fy;
      if (std::abs(coarse - sample_paint_field_grid(grid_, {origin_x + i * cell, origin_y + j * cell})) > tolerance)
        return false;
    }
    for (const auto& child : children) grid_.erase(child);
    auto* tile = grid_.write(parent);
    if (!tile) return false;
    *tile = samples;
    make_uniform_if_flat(parent);
    return true;
  }

  PaintFieldGrid base_, grid_;
  PaintFieldBrushMode mode_;
  double finest_cell_;
  std::unordered_map<PaintFieldTileKey, Touched, PaintFieldTileKeyHash> touched_;
  // Inflate/Pinch: accumulated signed offsets on the lattice of the first
  // dab's level, keyed by lattice coordinate.
  struct LatticeKeyHash final {
    std::size_t operator()(const std::pair<std::int64_t, std::int64_t>& key) const noexcept {
      return std::hash<std::int64_t>{}(key.first * 0x9e3779b97f4a7c15ll ^ key.second);
    }
  };
  std::unordered_map<std::pair<std::int64_t, std::int64_t>, double, LatticeKeyHash> offsets_;
  // Grab: per-stroke displacement (source - position) on the first step's lattice.
  std::unordered_map<std::pair<std::int64_t, std::int64_t>, Point, LatticeKeyHash> warp_;
  std::optional<std::int32_t> warp_level_;
  std::optional<std::int32_t> offset_level_;
  std::optional<PaintFieldGrid> offset_base_;
  std::optional<Box> offset_box_;
  double max_offset_{};
  double normal_step_{1.0};
  bool truncated_{};
};

}  // namespace vecto::core
