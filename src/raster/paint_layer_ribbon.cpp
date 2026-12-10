#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "paint_simd.hpp"
#include "paint_srgb_transfer.hpp"

#include <algorithm>
#include <cmath>

// Art and pattern brushes on Paint Layers: the textured ribbon (see
// add_ribbon_vertex) and its artwork sampling.
namespace vecto::core {
namespace {

std::int32_t floor_div(std::int64_t value, std::int64_t divisor) noexcept {
  return static_cast<std::int32_t>(value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor));
}

// The brush's Hue shift (degrees), Saturation and Brightness on a linear straight
// color, in sRGB hue/saturation/value as geometry::brush_vary_color applies them.
void vary_color(std::array<float, 3>& rgb, float hue, float saturation, float brightness) noexcept {
  const float r = paint_transfer::srgb_encode(rgb[0]);
  const float g = paint_transfer::srgb_encode(rgb[1]);
  const float b = paint_transfer::srgb_encode(rgb[2]);
  const float high = std::max({r, g, b});
  const float delta = high - std::min({r, g, b});
  float sector = 0;
  if (delta > 1e-6F) {
    sector = high == r ? (g - b) / delta : high == g ? (b - r) / delta + 2 : (r - g) / delta + 4;
  }
  // Hue in sixths of a turn, wrapped into 0..6.
  float h = sector + hue / 60;
  h -= 6 * std::floor(h / 6);
  const float value = high * brightness;
  const float chroma = value * (high > 0 ? delta / high : 0.F) * saturation;
  const float x = chroma * (1 - std::abs(std::fmod(h, 2.F) - 1));
  const float m = value - chroma;
  std::array<float, 3> out{};
  switch (std::clamp(int(h), 0, 5)) {
    case 0: out = {chroma, x, 0}; break;
    case 1: out = {x, chroma, 0}; break;
    case 2: out = {0, chroma, x}; break;
    case 3: out = {0, x, chroma}; break;
    case 4: out = {x, 0, chroma}; break;
    default: out = {chroma, 0, x}; break;
  }
  for (std::size_t c = 0; c < 3; ++c) rgb[c] = paint_transfer::srgb_decode(out[c] + m);
}

}  // namespace

// Art brushes re-fit their artwork to the stroke's length, so everything painted
// recomposites (the dabs themselves never change).
void PaintLayerStroke::set_artwork_length(double length) {
  if (!settings_.texture || !settings_.texture->artwork || length == artwork_length_) return;
  artwork_length_ = length;
  if (settings_.texture->artwork->pattern) plan_pattern();
  for (auto& [key, tile] : work_) {
    if (tile.painted[0] > tile.painted[2]) continue;
    tile.dirty = {std::min(tile.dirty[0], tile.painted[0]), std::min(tile.dirty[1], tile.painted[1]),
                  std::max(tile.dirty[2], tile.painted[2]), std::max(tile.dirty[3], tile.painted[3])};
    changed_ = true;
  }
}

// An artwork image at `at` (0..1 along it) and `across` (artwork heights from its
// middle), with the brush's stroke colorization. Returns alpha, sets straight RGB.
float PaintLayerStroke::sample_image(const PaintArtImage& image, double at, double across, std::array<float, 3>& rgb) const {
  const auto& map = *settings_.texture->artwork;
  const double fx = at * image.width - .5, fy = (kPaintArtAcross / 2 - across) / kPaintArtAcross * image.height - .5;
  if (fy < -1 || fy > image.height) return 0.F;
  const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
  const float tx = float(fx - ix), ty = float(fy - iy);
  // All four channels of a tap in one vector.
  auto sum = paint_simd::splat(0.F);
  const auto unit = paint_simd::splat(1.F / 65535.F);
  for (int j = 0; j < 2; ++j)
    for (int i = 0; i < 2; ++i) {
      const int sx = std::clamp(ix + i, 0, image.width - 1), sy = iy + j;
      if (sy < 0 || sy >= image.height) continue;
      const float weight = (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
      const auto* texel = image.texels.data() + (std::size_t(sy) * std::size_t(image.width) + std::size_t(sx)) * 4;
      sum = sum + paint_simd::splat(weight) * paint_simd::load_u16(texel) * unit;
    }
  std::array<float, 4> sample{};
  paint_simd::store(sample.data(), sum);
  const float alpha = sample[3];
  if (alpha <= 1e-5F) return 0.F;
  if (map.colors.empty()) {
    rgb = {sample[0] / alpha, sample[1] / alpha, sample[2] / alpha};
  } else {
    // Stroke colorization by the artwork's grey level, looked up in sRGB.
    const float luma = std::clamp((.2126F * sample[0] + .7152F * sample[1] + .0722F * sample[2]) / alpha, 0.F, 1.F);
    const float encoded = luma <= .0031308F ? 12.92F * luma : 1.055F * std::pow(luma, 1 / 2.4F) - .055F;
    rgb = map.colors[std::size_t(std::clamp(encoded, 0.F, 1.F) * float(map.colors.size() - 1) + .5F)];
  }
  return alpha;
}

// The artwork at a stroke position (layer pixels along the stroke; artwork
// heights across it): art stretches one image through the inverted vector
// fitting, pattern brushes look up the planned tile there.
float PaintLayerStroke::sample_artwork(double along, double across, std::array<float, 3>& rgb) const {
  if (!(artwork_length_ > 0)) return 0.F;
  const auto& map = *settings_.texture->artwork;
  if (!map.pattern) {
    const double at = map.artwork_at(along / artwork_length_, artwork_length_);
    return at >= 0 && at <= 1 ? sample_image(*map.image, at, across, rgb) : 0.F;
  }
  // Tiles are planned in order along the stroke and may overlap their neighbours.
  const auto first = std::ranges::lower_bound(
      plan_, along - plan_max_half_length_, {}, &PlannedTile::center);
  const double last_center = along + plan_max_half_length_;
  float best = 0;
  for (auto it = first; it != plan_.end() && it->center <= last_center; ++it) {
    const double at = (along - it->center) / (it->length * it->stretch) + .5;
    if (!(at >= 0 && at <= 1)) continue;
    std::array<float, 3> color{};
    const float alpha = sample_image(*it->image, at, across, color);
    if (alpha > best) { best = alpha; rgb = color; }
  }
  return best;
}

// Vector pattern placement (plan_pattern_tiles): start/end tiles flush with the
// ends, a whole number of middle tiles; touching or overlapping tiles stretch so
// seamless designs meet, tiles with gaps keep their shape and share the slack.
void PaintLayerStroke::plan_pattern() {
  plan_.clear();
  plan_max_half_length_ = 0;
  const auto& map = *settings_.texture->artwork;
  const double length = artwork_length_;
  if (!(length > 0) || !(map.step > 0) || map.middle.empty()) return;
  const double overlap = map.tile_length - map.step;
  double start = map.start.image ? map.start.length : 0, end = map.end.image ? map.end.length : 0, cap = 1;
  if (start + end > length) { cap = length / (start + end); start *= cap; end *= cap; }
  const double middle = length - start - end;
  std::size_t index = 0;
  const auto tile = [&]() -> const PaintArtworkMap::Tile& {
    // Every shape, one random variant group, or the groups in order.
    const std::size_t groups = map.middle.size() - 1;
    const std::size_t i = index++;
    if (groups == 0 || map.variants == BrushVariants::all) return map.middle[0];
    if (map.variants == BrushVariants::random)
      return map.middle[1 + std::min(groups - 1, std::size_t(brush_random(map.seed, i, 60) * double(groups)))];
    return map.middle[1 + i % groups];
  };
  const auto push = [&](double center, const PaintArtworkMap::Tile& t, double stretch) {
    if (!t.image) return;
    plan_.push_back({center, t.length, stretch, t.image.get()});
    plan_max_half_length_ = std::max(plan_max_half_length_, std::abs(t.length * stretch) / 2);
  };
  if (start > 0) push(start / 2, map.start, cap);
  if (middle > 1e-9) {
    const double count = std::min(4096.0, std::max(1.0, std::round((middle - overlap) / map.step)));
    if (overlap >= 0) {
      const double stretch = middle / (count * map.step + overlap);
      for (double i = 0; i < count; ++i) push(start + stretch * (map.tile_length / 2 + i * map.step), tile(), stretch);
    } else if (count == 1) {
      push(start + middle / 2, tile(), 1);
    } else {
      const double spacing = (middle - map.tile_length) / (count - 1);
      for (double i = 0; i < count; ++i) push(start + map.tile_length / 2 + i * spacing, tile(), 1);
    }
  }
  if (end > 0) push(length - end / 2, map.end, cap);
}

// Art brushes paint a textured ribbon along the stroke: consecutive vertices span quads, which are filled in stroke order,
// so folds in tight loops overlap the way vector strokes do and later parts of
// the stroke always lie over earlier ones.
void PaintLayerStroke::add_ribbon_vertex(const PaintStrokeOp& op) {
  if (!settings_.texture || !settings_.texture->artwork) return;
  const auto* frame = op.dab.frame.get();
  if (frame) {
    if (frames_.size() <= frame->index) frames_.resize(std::size_t(frame->index) + 1);
    frames_[frame->index] = op.dab.frame;
  }
  const double x = op.dab.x, y = op.dab.y, lx = op.dab.axes[0], ly = op.dab.axes[1];
  ribbon_.push_back({x, y, x + lx, y + ly, x - lx, y - ly, op.length, frame ? frame->index + 1 : 0U,
      op.dab.color[0], op.dab.color[1], op.dab.color[2]});
  if (ribbon_.size() < 2) return;
  register_ribbon_quad(std::uint32_t(ribbon_.size() - 2));
  untangle_ribbon_edge(0);
  untangle_ribbon_edge(1);
}

void PaintLayerStroke::register_ribbon_quad(std::uint32_t q) {
  const auto& a = ribbon_[q];
  const auto& b = ribbon_[q + 1];
  const double left = std::min({a.left_x, a.right_x, b.left_x, b.right_x});
  const double right = std::max({a.left_x, a.right_x, b.left_x, b.right_x});
  const double top = std::min({a.left_y, a.right_y, b.left_y, b.right_y});
  const double bottom = std::max({a.left_y, a.right_y, b.left_y, b.right_y});
  if (!std::isfinite(left) || right - left > 65536 || bottom - top > 65536) return;
  constexpr double first_pixel = double(1 - kPaintTileCoordinateLimit) * kPaintTileSize;
  constexpr double last_pixel = double(kPaintTileCoordinateLimit) * kPaintTileSize - 1;
  const auto x0 = std::int64_t(std::max(first_pixel, std::floor(left))), x1 = std::int64_t(std::min(last_pixel, std::ceil(right)));
  const auto y0 = std::int64_t(std::max(first_pixel, std::floor(top))), y1 = std::int64_t(std::min(last_pixel, std::ceil(bottom)));
  if (x0 > x1 || y0 > y1) return;
  for (auto ty = floor_div(y0, kPaintTileSize); ty <= floor_div(y1, kPaintTileSize); ++ty)
    for (auto tx = floor_div(x0, kPaintTileSize); tx <= floor_div(x1, kPaintTileSize); ++tx) {
      if (settings_.mode == PaintStrokeMode::erase && !base_.contains({tx, ty}) && !work_.contains({tx, ty})) continue;
      auto* tile = work({tx, ty});
      if (!tile) continue;
      allocate(*tile);
      // Quads arrive in stroke order; an untangled quad registers again and
      // only joins tiles it was not in yet.
      if (tile->quads.empty() || tile->quads.back() < q) tile->quads.push_back(q);
      else if (std::ranges::find(tile->quads, q) == tile->quads.end())
        tile->quads.insert(std::ranges::upper_bound(tile->quads, q), q);
      if (settings_.texture->stroke && tile->shade.empty()) tile->shade.assign(kPaintTilePixels, -1.F);
      if (settings_.texture->owner && tile->owner.empty()) tile->owner.assign(kPaintTilePixels, 0U);
      const std::int64_t ox = std::int64_t(tx) * kPaintTileSize, oy = std::int64_t(ty) * kPaintTileSize;
      const DirtyRect rect{int(std::max(x0, ox) - ox), int(std::max(y0, oy) - oy),
                           int(std::min(x1, ox + kPaintTileSize - 1) - ox), int(std::min(y1, oy + kPaintTileSize - 1) - oy)};
      for (auto* r : {&tile->dirty, &tile->painted})
        *r = {std::min((*r)[0], rect[0]), std::min((*r)[1], rect[1]), std::max((*r)[2], rect[2]), std::max((*r)[3], rect[3])};
    }
  changed_ = true;
}

// Inside a turn tighter than half the ribbon, an edge runs backwards and then
// forwards again, crossing itself: a swallowtail loop whose quads fold over and
// whose rim would cross the ribbon. When the newest edge segment crosses an
// earlier one, the edge points in between collapse onto the crossing, which is
// the inner corner, and their quads fan around it.
void PaintLayerStroke::untangle_ribbon_edge(int side) {
  const std::size_t n = ribbon_.size() - 1;
  if (n < 3) return;
  const auto point = [&](std::size_t i) {
    const auto& v = ribbon_[i];
    return side == 0 ? std::array<double, 2>{v.left_x, v.left_y} : std::array<double, 2>{v.right_x, v.right_y};
  };
  const auto a = point(n - 1), b = point(n);
  const double dx = b[0] - a[0], dy = b[1] - a[1];
  // Loops span at most a few ribbon widths of stroke.
  const auto& newest = ribbon_[n];
  const double reach = 3 * std::hypot(newest.left_x - newest.x, newest.left_y - newest.y) + 8;
  for (std::size_t j = n - 2; j >= 1 && newest.along - ribbon_[j].along <= reach && n - j < 4096; --j) {
    const auto c = point(j - 1), d = point(j);
    const double ex = d[0] - c[0], ey = d[1] - c[1];
    const double denominator = dx * ey - dy * ex;
    if (std::abs(denominator) < 1e-12) continue;
    const double t = ((c[0] - a[0]) * ey - (c[1] - a[1]) * ex) / denominator;
    const double u = ((c[0] - a[0]) * dy - (c[1] - a[1]) * dx) / denominator;
    if (t <= 0 || t >= 1 || u <= 0 || u >= 1) continue;
    const double cx = a[0] + dx * t, cy = a[1] + dy * t;
    for (std::size_t i = j; i < n; ++i) {
      auto& v = ribbon_[i];
      (side == 0 ? v.left_x : v.right_x) = cx;
      (side == 0 ? v.left_y : v.right_y) = cy;
    }
    // The collapsed quads now reach the crossing; the pixels the loop covered
    // are composited again.
    for (std::size_t q = j - 1; q < n; ++q) register_ribbon_quad(std::uint32_t(q));
    return;
  }
}

void PaintLayerStroke::fill_ribbon(const PaintTileKey& key, const Work& tile, int first_row, int last_row,
                                   std::vector<std::array<float, 4>>& out, std::vector<std::uint32_t>& owners) const {
  out.assign(std::size_t(last_row - first_row + 1) * kPaintTileSize, {0, 0, 0, 0});
  if (settings_.texture->stroke) owners.assign(out.size(), 0U);
  const double ox = double(key.x) * kPaintTileSize, oy = double(key.y) * kPaintTileSize;
  struct Corner { double x, y, along, across; };
  // Stroke textures take the frame of the nearer vertex: its edge, pressure and
  // along-stroke coordinates, as dabs give theirs.
  const RibbonVertex* first = nullptr;
  const RibbonVertex* second = nullptr;
  // Ribbon triangles wind one way; where the path turns tighter than half the
  // ribbon, the inner edge runs backwards and its triangles fold over. Folded
  // triangles only fill pixels no unfolded part covers (closing inner corners
  // without notches), and any unfolded part paints over them.
  const bool dynamics = settings_.texture->artwork->color_dynamics;
  thread_local std::vector<std::uint8_t> folded_pixels;
  folded_pixels.assign(out.size(), 0);
  const auto fill = [&](const Corner& p0, const Corner& p1, const Corner& p2) {
    double area = (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
    if (std::abs(area) < 1e-12) return;
    const bool folded = area < 0;
    if (folded) area = -area;
    const Corner* c[3] = {&p0, folded ? &p2 : &p1, folded ? &p1 : &p2};
    const double min_y = std::min({c[0]->y, c[1]->y, c[2]->y}) - oy, max_y = std::max({c[0]->y, c[1]->y, c[2]->y}) - oy;
    const double min_x = std::min({c[0]->x, c[1]->x, c[2]->x}) - ox, max_x = std::max({c[0]->x, c[1]->x, c[2]->x}) - ox;
    const int ya = std::max(first_row, int(std::ceil(min_y - .5))), yb = std::min(last_row, int(std::floor(max_y - .5)));
    const int xa = std::max(0, int(std::ceil(min_x - .5))), xb = std::min(kPaintTileSize - 1, int(std::floor(max_x - .5)));
    // Edge functions with a top-left rule: shared edges cover each pixel once.
    const auto edge = [&](const Corner& a, const Corner& b, double px, double py) {
      return (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
    };
    const auto top_left = [](const Corner& a, const Corner& b) { return (a.y == b.y && b.x < a.x) || b.y < a.y; };
    const bool tl0 = top_left(*c[1], *c[2]), tl1 = top_left(*c[2], *c[0]), tl2 = top_left(*c[0], *c[1]);
    // Each edge function is linear along a row: its root bounds the row's
    // covered span. The span is grown by a pixel, so only pixels certainly
    // outside are skipped and the exact test below decides the rest.
    struct Bound { const Corner* a; const Corner* b; double slope, origin; };
    std::array<Bound, 3> bounds{};
    const std::array<std::array<const Corner*, 2>, 3> edges{{{c[1], c[2]}, {c[2], c[0]}, {c[0], c[1]}}};
    for (std::size_t i = 0; i < 3; ++i) {
      const auto& [a, b] = edges[i];
      bounds[i] = {a, b, a->y == b->y ? 0. : (b->x - a->x) / (b->y - a->y), a->x - ox - .5};
    }
    for (int y = ya; y <= yb; ++y) {
      const double py = oy + y + .5;
      double low = xa, high = xb;
      bool outside = false;
      for (const auto& [a, b, slope, origin] : bounds) {
        if (b->y == a->y) {
          outside = outside || edge(*a, *b, a->x, py) < 0;
          continue;
        }
        const double root = origin + slope * (py - a->y);
        if (b->y < a->y) low = std::max(low, std::floor(root) - 1);
        else high = std::min(high, std::ceil(root) + 1);
      }
      if (outside || low > high) continue;
      for (int x = int(low); x <= int(high); ++x) {
        const double px = ox + x + .5;
        const double w0 = edge(*c[1], *c[2], px, py), w1 = edge(*c[2], *c[0], px, py), w2 = edge(*c[0], *c[1], px, py);
        if (w0 < 0 || w1 < 0 || w2 < 0 || (w0 == 0 && !tl0) || (w1 == 0 && !tl1) || (w2 == 0 && !tl2)) continue;
        const double along = (w0 * c[0]->along + w1 * c[1]->along + w2 * c[2]->along) / area;
        const double across = (w0 * c[0]->across + w1 * c[1]->across + w2 * c[2]->across) / area;
        std::array<float, 3> rgb{};
        const float alpha = sample_artwork(along, across, rgb);
        if (alpha <= 0) continue;
        if (dynamics) {
          const double span = second->along - first->along;
          const float t = span > 0 ? float(std::clamp((along - first->along) / span, 0.0, 1.0)) : 0.F;
          vary_color(rgb, std::lerp(first->hue, second->hue, t), std::lerp(first->saturation, second->saturation, t),
              std::lerp(first->brightness, second->brightness, t));
        }
        // The warped artwork is one shape, as on vector strokes: overlaps (folds,
        // self-crossings) never build up. The most opaque part wins, and on ties
        // the later part of the stroke lies over the earlier.
        const auto at = std::size_t(y - first_row) * kPaintTileSize + std::size_t(x);
        auto& p = out[at];
        auto& weak = folded_pixels[at];
        if (folded ? (p[3] > 0 && !weak) || alpha < p[3] : !weak && alpha < p[3]) continue;
        p = {rgb[0] * alpha, rgb[1] * alpha, rgb[2] * alpha, alpha};
        weak = folded;
        if (!owners.empty()) owners[at] = 2 * along < first->along + second->along ? first->owner : second->owner;
      }
    }
  };
  constexpr double half = kPaintArtAcross / 2;
  for (const auto q : tile.quads) {
    const auto& a = ribbon_[q];
    const auto& b = ribbon_[q + 1];
    first = &a;
    second = &b;
    const Corner al{a.left_x, a.left_y, a.along, half}, ar{a.right_x, a.right_y, a.along, -half};
    const Corner bl{b.left_x, b.left_y, b.along, half}, br{b.right_x, b.right_y, b.along, -half};
    fill(al, ar, bl);
    fill(ar, br, bl);
  }
}

}  // namespace vecto::core
