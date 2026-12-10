#include "paint_brush_artwork.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstring>
#include <map>
#include <mutex>

namespace vecto::core {
namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();

// Pieces of one stamp retain source shape order and individual opacity.
std::vector<PaintArtPiece> pieces(const std::vector<const BrushArtShape*>& shapes, bool keep_colors,
                                  double low, double high, double center) {
  std::vector<PaintArtPiece> result;
  if (shapes.empty()) return result;
  if (!keep_colors) {
    if (auto tip = paint_art_tip(shapes, low, high, center)) result.push_back({std::move(tip), std::nullopt});
    return result;
  }
  for (const auto* shape : shapes) {
    if (auto tip = paint_art_tip({shape}, low, high, center)) {
      result.push_back({std::move(tip), shape->color});
    }
  }
  return result;
}

std::pair<double, double> extent(const std::vector<const BrushArtShape*>& shapes) {
  double low = kInfinity, high = -kInfinity;
  for (const auto* shape : shapes)
    for (const auto& contour : shape->contours)
      for (const auto& point : contour) { low = std::min(low, point.x); high = std::max(high, point.x); }
  return {low, high};
}

// Rasterizes artwork (x in [-length/2, length/2], y across) into premultiplied
// linear RGBA: each shape by its own fill rule with 4x4 supersampling (scanlines
// of exact horizontal coverage), composited in order with its color's alpha.
std::shared_ptr<const PaintArtImage> rasterize(const std::vector<const BrushArtShape*>& shapes, double length) {
  auto image = std::make_shared<PaintArtImage>();
  image->width = std::clamp(int(std::lround(length * 96)), 64, 4096);
  image->height = 128;
  const int w = image->width, h = image->height;
  const double sx = w / length, sy = h / kPaintArtAcross;  // texels per artwork unit
  std::vector<std::array<float, 4>> pixels(std::size_t(w) * std::size_t(h), {0, 0, 0, 0});
  std::vector<float> coverage(std::size_t(w) * std::size_t(h));
  struct Crossing { double x; int winding; };
  std::vector<Crossing> crossings;
  for (const auto* shape : shapes) {
    std::ranges::fill(coverage, 0.F);
    constexpr int kSub = 4;
    for (int row = 0; row < h * kSub; ++row) {
      // Sample y in artwork units: rows run from the top (+across/2) down.
      const double y = kPaintArtAcross / 2 - (row + .5) / (sy * kSub);
      crossings.clear();
      for (const auto& contour : shape->contours)
        for (std::size_t k = 0; k < contour.size(); ++k) {
          const auto a = contour[k], b = contour[(k + 1) % contour.size()];
          if ((a.y <= y) == (b.y <= y)) continue;
          const double x = a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x);
          crossings.push_back({(x + length / 2) * sx, b.y > a.y ? 1 : -1});
        }
      std::ranges::sort(crossings, {}, &Crossing::x);
      int winding = 0;
      for (std::size_t c = 0; c + 1 < crossings.size(); ++c) {
        winding += crossings[c].winding;
        const bool inside = shape->even_odd ? (c % 2) == 0 : winding != 0;
        if (!inside) continue;
        const double x0 = std::clamp(crossings[c].x, 0.0, double(w)), x1 = std::clamp(crossings[c + 1].x, 0.0, double(w));
        auto* line = coverage.data() + std::size_t(row / kSub) * std::size_t(w);
        for (int x = int(x0); x < w && x < x1; ++x)
          line[x] += float((std::min(x1, double(x + 1)) - std::max(x0, double(x))) / kSub);
      }
    }
    const auto linear = color_in_space(shape->color, ColorSpace::linear_srgb);
    const float alpha = float(std::clamp(shape->color.alpha, 0.0, 1.0));
    for (std::size_t i = 0; i < pixels.size(); ++i) {
      const float a = std::min(coverage[i], 1.F) * alpha;
      if (a <= 0) continue;
      auto& p = pixels[i];
      p = {float(linear.red) * a + p[0] * (1 - a), float(linear.green) * a + p[1] * (1 - a),
           float(linear.blue) * a + p[2] * (1 - a), a + p[3] * (1 - a)};
    }
  }
  image->texels.resize(pixels.size() * 4);
  for (std::size_t i = 0; i < pixels.size(); ++i)
    for (std::size_t c = 0; c < 4; ++c)
      image->texels[i * 4 + c] = std::uint16_t(std::clamp(pixels[i][c], 0.F, 1.F) * 65535.F + .5F);
  return image;
}

// A pattern tile's image: middle tiles keep the artwork origin at their center,
// start/end tiles are centered on their own bounds so they sit flush with the
// stroke ends.
std::optional<PaintArtTile> tile(const std::vector<const BrushArtShape*>& shapes, bool centered_on_bounds) {
  if (shapes.empty()) return std::nullopt;
  auto [low, high] = extent(shapes);
  if (!(high > low)) return std::nullopt;
  const double center = centered_on_bounds ? (low + high) / 2 : 0;
  const double half = centered_on_bounds ? (high - low) / 2 : std::max(std::abs(low), std::abs(high));
  std::vector<BrushArtShape> shifted;
  for (const auto* shape : shapes) {
    auto copy = *shape;
    for (auto& contour : copy.contours)
      for (auto& p : contour) p.x -= center;
    shifted.push_back(std::move(copy));
  }
  std::vector<const BrushArtShape*> pointers;
  for (const auto& shape : shifted) pointers.push_back(&shape);
  return PaintArtTile{rasterize(pointers, 2 * half), centered_on_bounds ? high - low : 2 * half};
}

}  // namespace

namespace {
std::shared_ptr<const PaintArtwork> prepare(const AppearanceEntry& preset);
}  // namespace

// Preparation (artwork images, strip tips) is cached by everything it reads, so
// only a preset's first stroke (or its background preparation) pays for it.
std::shared_ptr<const PaintArtwork> prepare_paint_artwork(const AppearanceEntry& preset) {
  const auto family = preset.brush_family;
  if (family != BrushFamily::scatter && family != BrushFamily::pattern && family != BrushFamily::art) return nullptr;
  std::uint64_t key = 1469598103934665603ULL;
  const auto mix = [&](double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    key = (key ^ bits) * 1099511628211ULL;
  };
  mix(double(family)); mix(double(preset.brush_direction)); mix(preset.brush_flip_along); mix(preset.brush_flip_across);
  mix(preset.brush_preserve_color); mix(double(preset.brush_colorization));
  for (const auto& shape : preset.brush_art) {
    mix(shape.even_odd); mix(double(shape.part)); mix(shape.variant);
    mix(shape.color.red); mix(shape.color.green); mix(shape.color.blue); mix(shape.color.alpha);
    for (const auto& contour : shape.contours) {
      mix(double(contour.size()));
      for (const auto& point : contour) { mix(point.x); mix(point.y); }
    }
  }
  static std::mutex mutex;
  static std::map<std::uint64_t, std::shared_ptr<const PaintArtwork>> cache;
  {
    std::lock_guard lock(mutex);
    if (const auto found = cache.find(key); found != cache.end()) return found->second;
  }
  auto artwork = prepare(preset);
  std::lock_guard lock(mutex);
  // A handful of recent presets; their tips are also bounded by the tip cache.
  if (cache.size() >= 16) cache.clear();
  cache[key] = artwork;
  return artwork;
}

namespace {
std::shared_ptr<const PaintArtwork> prepare(const AppearanceEntry& preset) {
  const auto family = preset.brush_family;
  // Direction and flips apply to the artwork itself, as brush_source_point does
  // for vector strokes; stamps then follow the path without a further turn.
  std::vector<BrushArtShape> art = preset.brush_art;
  for (auto& shape : art)
    for (auto& contour : shape.contours)
      for (auto& p : contour) {
        switch (preset.brush_direction) {
          case BrushDirection::left: p = {-p.x, -p.y}; break;
          case BrushDirection::up: p = {-p.y, p.x}; break;
          case BrushDirection::down: p = {p.y, -p.x}; break;
          default: break;
        }
        if (preset.brush_flip_along) p.x = -p.x;
        if (preset.brush_flip_across) p.y = -p.y;
      }
  std::array<std::vector<const BrushArtShape*>, 3> parts;
  for (const auto& shape : art)
    if (family == BrushFamily::pattern || shape.part == BrushTilePart::middle)
      parts[std::size_t(shape.part)].push_back(&shape);
  const auto& middle = parts[0];
  if (middle.empty()) return nullptr;
  auto artwork = std::make_shared<PaintArtwork>();
  const bool keep = preset.brush_preserve_color || preset.brush_colorization != BrushColorization::original;
  for (const auto* shape : middle)
    for (const auto& contour : shape->contours)
      for (const auto& p : contour) artwork->tile_width = std::max(artwork->tile_width, std::abs(p.x) * 2);
  const double width = artwork->tile_width;
  std::map<std::uint32_t, std::vector<const BrushArtShape*>> groups;
  for (const auto* shape : middle) groups[shape->variant].push_back(shape);
  if (family == BrushFamily::art) {
    artwork->art = true;
    artwork->image = rasterize(middle, width);
  } else if (family == BrushFamily::pattern) {
    artwork->pattern = true;
    if (auto all = tile(middle, false)) artwork->all_tile = std::move(*all);
    for (const auto& [variant, shapes] : groups)
      if (auto group = tile(shapes, false)) artwork->variant_tiles.push_back(std::move(*group));
    artwork->start_tile = tile(parts[1], true);
    artwork->end_tile = tile(parts[2], true);
  } else {
    artwork->all = {pieces(middle, keep, -kInfinity, kInfinity, 0), 0, width, width / 2};
    for (const auto& [variant, shapes] : groups)
      artwork->variants.push_back({pieces(shapes, keep, -kInfinity, kInfinity, 0), 0, width, width / 2});
  }
  const auto has_color = [](const PaintArtStamp& stamp) {
    return std::ranges::any_of(stamp.pieces, [](const auto& piece) { return piece.color.has_value(); });
  };
  // Art and pattern images carry their colors; only scatter stamps need dab colors.
  artwork->colored = has_color(artwork->all) || std::ranges::any_of(artwork->variants, has_color);
  return artwork;
}
}  // namespace

std::shared_ptr<const PaintArtwork> prepare_paint_mask_artwork(const std::vector<BrushArtShape>& art) {
  std::vector<const BrushArtShape*> shapes;
  for (const auto& shape : art) shapes.push_back(&shape);
  if (shapes.empty()) return nullptr;
  auto artwork = std::make_shared<PaintArtwork>();
  for (const auto* shape : shapes)
    for (const auto& contour : shape->contours)
      for (const auto& p : contour) artwork->tile_width = std::max(artwork->tile_width, std::abs(p.x) * 2);
  artwork->all = {pieces(shapes, false, -kInfinity, kInfinity, 0), 0, artwork->tile_width, artwork->tile_width / 2};
  if (artwork->all.pieces.empty()) return nullptr;
  return artwork;
}

}  // namespace vecto::core
