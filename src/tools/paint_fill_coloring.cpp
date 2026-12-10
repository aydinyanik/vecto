#include "vecto/core/paint_fill.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

// Fill tool coloring workflow (docs/features/fill.md, FILL-002): lasso area
// picking, Fill Leftovers and Lines-mode recoloring.
namespace vecto::core {
namespace {
constexpr int S = kPaintTileSize;
int tile_coord(int p) { return p >= 0 ? p / S : (p + 1) / S - 1; }

// Pixel access to a copy-on-write tile map: reads see earlier writes.
class TileEditor {
 public:
  explicit TileEditor(const PaintLayerIntent& layer) : layer_(layer), tiles_(layer.tiles) {}
  [[nodiscard]] std::array<std::uint8_t, 4> straight(int x, int y) const {
    const auto* tile = find(x, y);
    if (!tile) return {};
    const auto i = index(x, y);
    if (tile->format() == PaintPixelFormat::rgba8) {
      std::array<std::uint8_t, 4> out;
      std::copy_n(tile->bytes().data() + i * 4, 4, out.begin());
      return out;
    }
    return PaintTile::encode_rgba8(tile->pixel(i), .5F);
  }
  [[nodiscard]] PaintPixel pixel(int x, int y) const {
    const auto* tile = find(x, y);
    return tile ? tile->pixel(index(x, y)) : PaintPixel{};
  }
  void set(int x, int y, const PaintPixel& value) {
    const PaintTileKey key{tile_coord(x), tile_coord(y)};
    auto& written = written_[key];
    if (!written) {
      const auto found = tiles_.find(key);
      written = found == tiles_.end() ? std::make_shared<PaintTile>(layer_.format) : std::make_shared<PaintTile>(*found->second);
      predecessor_[key] = found == tiles_.end() ? 0 : found->second->revision().id;
      tiles_[key] = written;
    }
    // Flat colors stay one value: rgba8 is rounded, not dithered.
    if (written->format() == PaintPixelFormat::rgba8) written->set_rgba8(index(x, y), PaintTile::encode_rgba8(value, .5F));
    else written->set_pixel(index(x, y), value);
  }
  [[nodiscard]] PaintTileMap finish() {
    for (auto& [key, tile] : written_) tile->stamp_revision(predecessor_[key], {0, 0, S - 1, S - 1});
    if (tiles_.size() > kMaximumPaintTiles) throw std::runtime_error("The fill exceeds the Paint Layer tile limit");
    return std::move(tiles_);
  }

 private:
  [[nodiscard]] const PaintTile* find(int x, int y) const {
    const auto found = tiles_.find({tile_coord(x), tile_coord(y)});
    return found == tiles_.end() ? nullptr : found->second.get();
  }
  static std::size_t index(int x, int y) {
    return std::size_t(y - tile_coord(y) * S) * S + std::size_t(x - tile_coord(x) * S);
  }
  const PaintLayerIntent& layer_;
  PaintTileMap tiles_;
  std::map<PaintTileKey, std::shared_ptr<PaintTile>> written_;
  std::map<PaintTileKey, std::uint64_t> predecessor_;
};

PaintPixel premultiplied(const std::array<std::uint8_t, 4>& straight) {
  PaintTile tile(PaintPixelFormat::rgba8);
  tile.set_rgba8(0, straight);
  return tile.pixel(0);
}
}  // namespace

std::vector<std::pair<int, int>> paint_fill_lasso_seeds(const PaintFillWalls& walls, const PixelMask& lasso, double fraction) {
  std::vector<std::pair<int, int>> seeds;
  if (lasso.empty() || walls.runs.empty()) return seeds;
  const auto d = walls.domain;
  const auto b = lasso.bounds();
  std::vector<std::size_t> total(walls.label_bounds.size()), inside(walls.label_bounds.size());
  std::vector<std::pair<int, int>> first(walls.label_bounds.size(), {-1, -1});
  for (int y = 0; y < d.height; ++y)
    for (auto r = walls.row_start[std::size_t(y)]; r < walls.row_start[std::size_t(y) + 1]; ++r) {
      const auto& run = walls.runs[r];
      total[run.label] += std::size_t(run.x1 - run.x0);
      const int gy = d.y + y;
      if (gy < b.y || gy >= b.y + b.height) continue;
      for (int x = std::max(run.x0, b.x - d.x); x < std::min(run.x1, b.x + b.width - d.x); ++x)
        if (lasso.at(d.x + x, gy) >= 128) {
          ++inside[run.label];
          if (first[run.label].first < 0) first[run.label] = {d.x + x, gy};
        }
    }
  for (std::size_t label = 0; label < total.size(); ++label)
    if (inside[label] && double(inside[label]) >= fraction * double(total[label])) seeds.push_back(first[label]);
  return seeds;
}

PaintTileMap fill_paint_leftovers(const PaintLayerIntent& layer, const PaintFillWalls& walls, int max_area,
                                  std::stop_token stop) {
  const auto d = walls.domain;
  const int w = d.width, h = d.height;
  TileEditor editor(layer);
  const auto index = [&](int x, int y) { return std::size_t(y) * std::size_t(w) + std::size_t(x); };
  const auto leftover = [&](int x, int y) {
    return !(walls.state[index(x, y)] & PaintFillWalls::kWall) && editor.straight(d.x + x, d.y + y)[3] < 128;
  };
  std::vector<std::uint8_t> seen(walls.state.size());
  std::vector<std::uint32_t> stamp(walls.state.size()), component, ring, next;
  std::uint32_t generation = 0;
  const int reach = 8 + int(std::ceil(std::sqrt(double(std::max(1, max_area)))));
  for (int sy = 0; sy < h; ++sy) {
    if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
    for (int sx = 0; sx < w; ++sx) {
      if (seen[index(sx, sy)] || !leftover(sx, sy)) continue;
      // One 4-connected leftover area; areas above the size are skipped whole.
      component.clear();
      component.push_back(std::uint32_t(index(sx, sy)));
      seen[index(sx, sy)] = 1;
      for (std::size_t head = 0; head < component.size(); ++head) {
        const int x = int(component[head] % std::uint32_t(w)), y = int(component[head] / std::uint32_t(w));
        for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
          const int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= w || ny >= h || seen[index(nx, ny)] || !leftover(nx, ny)) continue;
          seen[index(nx, ny)] = 1;
          component.push_back(std::uint32_t(index(nx, ny)));
        }
      }
      if (component.size() > std::size_t(max_area)) continue;
      // Grow outwards ring by ring; the first ring holding painted pixels of the
      // layer votes for the color (on a Color layer, its fills under the lines).
      ++generation;
      for (const auto i : component) stamp[i] = generation;
      std::map<std::array<std::uint8_t, 4>, std::size_t> votes;
      ring = component;
      for (int step = 0; step < reach && votes.empty() && !ring.empty(); ++step) {
        next.clear();
        for (const auto i : ring) {
          const int x = int(i % std::uint32_t(w)), y = int(i / std::uint32_t(w));
          for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= w || ny >= h || stamp[index(nx, ny)] == generation) continue;
            stamp[index(nx, ny)] = generation;
            const auto color = editor.straight(d.x + nx, d.y + ny);
            if (color[3] >= 128) ++votes[color];
            else next.push_back(std::uint32_t(index(nx, ny)));
          }
        }
        ring.swap(next);
      }
      if (votes.empty()) continue;
      const auto best = std::ranges::max_element(votes, {}, [](const auto& entry) { return entry.second; })->first;
      const auto color = premultiplied(best);
      for (const auto i : component) editor.set(d.x + int(i % std::uint32_t(w)), d.y + int(i / std::uint32_t(w)), color);
    }
  }
  return editor.finish();
}

PaintTileMap recolor_paint_lines(const PaintLayerIntent& layer, PixelRect domain, int x, int y, const PaintPixel& color,
                                 double tolerance, const PixelMask* selection, std::stop_token stop) {
  const float opacity = std::clamp(color[3], 0.F, 1.F);
  if (opacity <= 0.F || (selection && selection->empty())) return layer.tiles;
  TileEditor editor(layer);
  // A click beside a line takes the nearest visible pixel within a few pixels.
  if (editor.straight(x, y)[3] == 0) {
    bool found = false;
    for (int r = 1; r <= 6 && !found; ++r)
      for (int dy = -r; dy <= r && !found; ++dy)
        for (int dx = -r; dx <= r; ++dx)
          if (domain.contains(x + dx, y + dy) && editor.straight(x + dx, y + dy)[3] > 0) {
            x += dx; y += dy; found = true; break;
          }
    if (!found) return layer.tiles;
  }
  if (!domain.contains(x, y)) return layer.tiles;
  const auto seed = editor.straight(x, y);
  const int threshold = int(std::lround(std::clamp(tolerance, 0.0, 1.0) * 255));
  const auto similar = [&](const std::array<std::uint8_t, 4>& p) {
    if (p[3] == 0) return false;
    int diff = 0;
    for (std::size_t c = 0; c < 3; ++c) diff = std::max(diff, std::abs(int(p[c]) - int(seed[c])));
    return diff <= threshold;
  };
  const PaintPixel replacement{color[0] / color[3], color[1] / color[3], color[2] / color[3], 1.F};
  std::vector<std::uint8_t> seen(std::size_t(domain.width) * std::size_t(domain.height));
  const auto mark = [&](int px, int py) -> std::uint8_t& {
    return seen[std::size_t(py - domain.y) * std::size_t(domain.width) + std::size_t(px - domain.x)];
  };
  std::vector<std::pair<int, int>> queue{{x, y}};
  mark(x, y) = 1;
  for (std::size_t head = 0; head < queue.size(); ++head) {
    if ((head & 4095) == 0 && stop.stop_requested()) throw std::runtime_error("Fill canceled");
    const auto [px, py] = queue[head];
    const float amount = opacity * (selection ? selection->at(px, py) / 255.F : 1.F);
    if (amount > 0.F) {
      auto pixel = editor.pixel(px, py);
      for (std::size_t channel = 0; channel < 3; ++channel)
        pixel[channel] += (replacement[channel] * pixel[3] - pixel[channel]) * amount;
      editor.set(px, py, pixel);
    }
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        const int nx = px + dx, ny = py + dy;
        if ((!dx && !dy) || !domain.contains(nx, ny) || mark(nx, ny)) continue;
        mark(nx, ny) = 1;
        if (similar(editor.straight(nx, ny))) queue.emplace_back(nx, ny);
      }
  }
  return editor.finish();
}

}  // namespace vecto::core
