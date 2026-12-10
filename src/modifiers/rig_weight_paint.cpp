#include "vecto/core/rig_weight_paint.hpp"

#include "vecto/core/paint_field.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
constexpr std::int32_t kCells = kPaintFieldTileCells;
}  // namespace

RigWeightStroke::RigWeightStroke(const RigPartWeights& part, std::size_t bone, RigWeightPaintMode mode,
                                 std::optional<std::size_t> mirror_bone)
    : base_(part), bone_(bone), mode_(mode), mirror_bone_(mirror_bone) {
  if (bone_ > part.bones.size()) return;
  // A mirror Bone must be a different Bone: anything else paints through dab() alone.
  if (mirror_bone_ && (*mirror_bone_ == bone_ || *mirror_bone_ >= part.bones.size() || bone_ == part.bones.size()))
    mirror_bone_.reset();
  // The finest level and its tile range over every Bone's grid.
  std::optional<std::int32_t> finest;
  for (const auto& grid : part.bones)
    if (!grid.empty()) finest = std::min(finest.value_or(grid.levels().front()), grid.levels().front());
  if (!finest) return;
  level_ = *finest;
  std::optional<std::array<std::int32_t, 4>> range;
  for (const auto& grid : part.bones)
    for (const auto& [key, node] : grid.sorted()) {
      if (key.level != level_) continue;
      if (!range) range = std::array{key.x, key.y, key.x, key.y};
      auto& r = *range;
      r = {std::min(r[0], key.x), std::min(r[1], key.y), std::max(r[2], key.x), std::max(r[3], key.y)};
    }
  if (!range) return;
  tile_x0_ = (*range)[0];
  tile_y0_ = (*range)[1];
  tiles_x_ = (*range)[2] - tile_x0_ + 1;
  tiles_y_ = (*range)[3] - tile_y0_ + 1;
  if (std::size_t(tiles_x_) * std::size_t(tiles_y_) > kMaxPaintFieldTiles) return;
  cell_ = paint_field_cell_size(level_);
  columns_ = tiles_x_ * kCells + 1;
  rows_ = tiles_y_ * kCells + 1;
  const auto nodes = std::size_t(columns_) * std::size_t(rows_);
  start_.assign(part.bones.size() + 1, std::vector<float>(nodes));
  for (std::size_t b = 0; b < part.bones.size(); ++b) {
    if (part.bones[b].empty()) continue;
    for (std::int32_t j = 0; j < rows_; ++j)
      for (std::int32_t i = 0; i < columns_; ++i)
        start_[b][index(i, j)] = float(sample_paint_field_grid(part.bones[b], position(i, j)));
  }
  for (std::int32_t j = 0; j < rows_; ++j)
    for (std::int32_t i = 0; i < columns_; ++i)
      start_.back()[index(i, j)] = float(sample_rig_mush_mask(part, position(i, j)));
  values_ = start_;
  coverage_.assign(nodes, 0.0f);
  if (mirror_bone_) mirror_coverage_.assign(nodes, 0.0f);
  // The first mask stroke writes the whole range: unwritten tiles would read 0.
  dirty_.assign(std::size_t(tiles_x_) * std::size_t(tiles_y_), mush() && part.mush.empty() ? 1 : 0);
}

Point RigWeightStroke::position(std::int32_t i, std::int32_t j) const noexcept {
  return {(double(tile_x0_) * kCells + i) * cell_, (double(tile_y0_) * kCells + j) * cell_};
}

std::optional<RigWeightStroke::Box> RigWeightStroke::box(Point center, double radius) const noexcept {
  const double x0 = center.x / cell_ - double(tile_x0_) * kCells;
  const double y0 = center.y / cell_ - double(tile_y0_) * kCells;
  const double r = radius / cell_;
  if (!(std::isfinite(x0) && std::isfinite(y0) && std::isfinite(r) && r >= 0))
    return std::nullopt;
  const auto first = [](double value, std::int32_t count) {
    return static_cast<std::int32_t>(std::clamp(std::floor(value), 0.0, double(count)));
  };
  const auto last = [](double value, std::int32_t count) {
    return static_cast<std::int32_t>(std::clamp(std::ceil(value), -1.0, double(count - 1)));
  };
  const Box b{first(x0 - r, columns_), first(y0 - r, rows_),
              last(x0 + r, columns_), last(y0 + r, rows_)};
  if (b.i0 > b.i1 || b.j0 > b.j1) return std::nullopt;
  return b;
}

double RigWeightStroke::sample(const std::vector<float>& values, Point at) const noexcept {
  const double u = std::clamp(at.x / cell_ - double(tile_x0_) * kCells, 0.0, double(columns_ - 1));
  const double v = std::clamp(at.y / cell_ - double(tile_y0_) * kCells, 0.0, double(rows_ - 1));
  const auto i = std::min(std::int32_t(u), columns_ - 2), j = std::min(std::int32_t(v), rows_ - 2);
  const double fx = u - i, fy = v - j;
  return (values[index(i, j)] * (1 - fx) + values[index(i + 1, j)] * fx) * (1 - fy) +
      (values[index(i, j + 1)] * (1 - fx) + values[index(i + 1, j + 1)] * fx) * fy;
}

void RigWeightStroke::set_active(std::size_t node, std::size_t bone, double value) {
  value = std::clamp(value, 0.0, 1.0);
  if (mush()) { values_.back()[node] = float(value); return; }
  // The other painted Bone, when this stroke has reached this node for it too.
  std::optional<std::size_t> other;
  if (mirror_bone_) {
    const bool on_mirror = bone == *mirror_bone_;
    if ((on_mirror ? coverage_ : mirror_coverage_)[node] > 0) other = on_mirror ? bone_ : *mirror_bone_;
  }
  double before = start_[bone][node], fixed = value, other_value = 0;
  if (other) {
    // The Bone just painted keeps its value; the other gives up what no longer fits.
    other_value = std::min<double>(values_[*other][node], 1.0 - value);
    before += start_[*other][node];
    fixed += other_value;
  }
  // The other Bones and the share at rest keep their proportions.
  const double scale = before < 1.0 - 1e-6 ? (1.0 - fixed) / (1.0 - before) : 0.0;
  for (std::size_t b = 0; b + 1 < values_.size(); ++b) {
    if (b == bone) values_[b][node] = float(value);
    else if (other && b == *other) values_[b][node] = float(other_value);
    else values_[b][node] = float(std::clamp(start_[b][node] * scale, 0.0, 1.0));
  }
}

void RigWeightStroke::touch(const Box& box) {
  // Tile t owns nodes t*kCells .. (t+1)*kCells; a node on a seam touches both tiles.
  const auto t0 = [](std::int32_t n) { return std::max(0, (n - 1) / kCells); };
  const auto t1 = [](std::int32_t n, std::int32_t tiles) { return std::min(tiles - 1, n / kCells); };
  for (auto ty = t0(box.j0); ty <= t1(box.j1, tiles_y_); ++ty)
    for (auto tx = t0(box.i0); tx <= t1(box.i1, tiles_x_); ++tx) dirty_[std::size_t(ty) * std::size_t(tiles_x_) + std::size_t(tx)] = 1;
}

void RigWeightStroke::dab(const RigWeightDab& dab) {
  if (!valid() || !(dab.radius > 0)) return;
  const auto area = box(dab.center, dab.radius);
  if (!area) return;
  if (mode_ == RigWeightPaintMode::smooth) {
    // Rings at 30%, 60% and 90% of the radius, as the Paint Field Blur; averaging
    // normalized weights keeps them normalized. The mask smooths on its own.
    std::array<Point, 24> kernel{};
    static constexpr std::array<double, 3> kRingWeights{1.0, 0.8, 0.55};
    for (int k = 0; k < 24; ++k) {
      const int ring = k / 8;
      const double angle = (k % 8) * 0.785398163397448 + ring * 0.261799387799332;
      const double distance = dab.radius * 0.3 * (ring + 1);
      kernel[std::size_t(k)] = {std::cos(angle) * distance, std::sin(angle) * distance};
    }
    const auto before = values_;
    for (auto j = area->j0; j <= area->j1; ++j)
      for (auto i = area->i0; i <= area->i1; ++i) {
        const auto p = position(i, j);
        const double f = paint_field_falloff(std::hypot(p.x - dab.center.x, p.y - dab.center.y), dab.radius, dab.hardness);
        if (f <= 0) continue;
        const double amount = std::clamp(f * dab.flow * dab.strength, 0.0, 1.0);
        const auto node = index(i, j);
        const std::size_t first = mush() ? values_.size() - 1 : 0, last = mush() ? values_.size() : values_.size() - 1;
        for (std::size_t b = first; b < last; ++b) {
          double mean = 2.0 * before[b][node], weight = 2.0;
          for (std::size_t k = 0; k < kernel.size(); ++k) {
            mean += kRingWeights[k / 8] * sample(before[b], {p.x + kernel[k].x, p.y + kernel[k].y});
            weight += kRingWeights[k / 8];
          }
          values_[b][node] = float(values_[b][node] + (mean / weight - values_[b][node]) * amount);
        }
      }
    touch(*area);
    return;
  }
  paint_channel(dab, bone_, coverage_);
}

void RigWeightStroke::mirror_dab(const RigWeightDab& dab) {
  if (!valid() || !(dab.radius > 0)) return;
  if (!mirror_bone_ || mode_ == RigWeightPaintMode::smooth || mush()) {
    this->dab(dab);
    return;
  }
  paint_channel(dab, *mirror_bone_, mirror_coverage_);
}

void RigWeightStroke::paint_channel(const RigWeightDab& dab, std::size_t bone, std::vector<float>& coverage_of) {
  const auto area = box(dab.center, dab.radius);
  if (!area) return;
  const bool add = mode_ == RigWeightPaintMode::add;
  for (auto j = area->j0; j <= area->j1; ++j)
    for (auto i = area->i0; i <= area->i1; ++i) {
      const auto p = position(i, j);
      const double f = paint_field_falloff(std::hypot(p.x - dab.center.x, p.y - dab.center.y), dab.radius, dab.hardness);
      if (f <= 0) continue;
      const auto node = index(i, j);
      auto& coverage = coverage_of[node];
      coverage = float(coverage + std::clamp(f * dab.flow, 0.0, 1.0) * (1.0 - coverage));
      const double base = start_[bone][node];
      const double amount = std::clamp(dab.strength, 0.0, 1.0) * coverage;
      const double next = add ? base + (1.0 - base) * amount : base * (1.0 - amount);
      // Coverage only grows, so the stroke stays monotonic against its base.
      const double current = values_[bone][node];
      set_active(node, bone, add ? std::max(current, next) : std::min(current, next));
    }
  touch(*area);
}

void RigWeightStroke::mirror_from(double axis, bool to_right, std::span<const std::optional<std::size_t>> partners,
                                  const std::function<const RigPartWeights*(Point)>& source) {
  if (!valid()) return;
  const auto bones = values_.size() - 1;
  for (std::int32_t j = 0; j < rows_; ++j)
    for (std::int32_t i = 0; i < columns_; ++i) {
      const auto p = position(i, j);
      if (to_right ? p.x <= axis : p.x >= axis) continue;
      const Point from{2 * axis - p.x, p.y};
      const auto* part = source(from);
      if (!part) continue;
      const auto node = index(i, j);
      if (mush()) {
        values_.back()[node] = float(sample_rig_mush_mask(*part, from));
        continue;
      }
      double total = 0;
      for (std::size_t b = 0; b < bones && b < partners.size(); ++b) {
        const auto partner = partners[b];
        const bool has_grid = partner && *partner < part->bones.size() && !part->bones[*partner].empty();
        values_[b][node] = has_grid ? float(sample_paint_field_grid(part->bones[*partner], from)) : 0.0f;
        total += values_[b][node];
      }
      // Along the artwork's edge sampling fades toward nothing; that is not a share at rest.
      if (total > 1e-6 && total < 1 && !part->coverage.empty() && sample_paint_field_grid(part->coverage, from) < 0.999)
        for (std::size_t b = 0; b < bones; ++b) values_[b][node] = float(values_[b][node] / total);
    }
  std::ranges::fill(dirty_, 1);
}

void RigWeightStroke::assign(double value, std::span<const RigWeightDab> stamps) {
  if (!valid()) return;
  if (stamps.empty()) {
    for (std::size_t node = 0; node < coverage_.size(); ++node) set_active(node, value);
    std::ranges::fill(dirty_, 1);
    return;
  }
  // The strongest stamp wins where stamps overlap.
  std::ranges::fill(coverage_, 0.0f);
  for (const auto& stamp : stamps) {
    const auto area = box(stamp.center, stamp.radius);
    if (!area) continue;
    for (auto j = area->j0; j <= area->j1; ++j)
      for (auto i = area->i0; i <= area->i1; ++i) {
        const auto p = position(i, j);
        const double f = paint_field_falloff(std::hypot(p.x - stamp.center.x, p.y - stamp.center.y), stamp.radius,
                                             stamp.hardness);
        auto& coverage = coverage_[index(i, j)];
        coverage = std::max(coverage, float(f));
      }
    touch(*area);
  }
  for (std::size_t node = 0; node < coverage_.size(); ++node)
    if (coverage_[node] > 0) set_active(node, start_[bone_][node] + (value - start_[bone_][node]) * coverage_[node]);
}

RigPartWeights RigWeightStroke::result() const {
  RigPartWeights part = base_;
  if (!valid()) return part;
  for (std::size_t b = 0; b < values_.size(); ++b) {
    const bool mask = b == part.bones.size();
    if (mask != mush()) continue;
    auto& grid = mask ? part.mush : part.bones[b];
    for (std::int32_t ty = 0; ty < tiles_y_; ++ty)
      for (std::int32_t tx = 0; tx < tiles_x_; ++tx) {
        if (!dirty_[std::size_t(ty) * std::size_t(tiles_x_) + std::size_t(tx)]) continue;
        PaintFieldTile tile{};
        bool uniform = true;
        for (int sy = 0; sy < kPaintFieldTileSamples; ++sy)
          for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
            const auto value = paint_field_quantize(values_[b][index(tx * kCells + sx, ty * kCells + sy)]);
            tile[std::size_t(sy * kPaintFieldTileSamples + sx)] = value;
            uniform = uniform && value == tile[0];
          }
        const PaintFieldTileKey key{level_, tile_x0_ + tx, tile_y0_ + ty};
        // A mask keeps its zero tiles: an empty mask means full strength.
        if (uniform && tile[0] == 0 && !mask) grid.erase(key);
        else if (uniform) (void)grid.set_uniform(key, tile[0]);
        else if (auto* samples = grid.write(key)) *samples = tile;
      }
  }
  return part;
}

}  // namespace vecto::core
