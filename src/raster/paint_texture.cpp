#include "vecto/core/paint_texture.hpp"
#include "paint_stroke_parallel.hpp"

#include <bit>
#include <limits>
#include <map>
#include <mutex>

// Raster bakes of the brush textures in src/geometry/brush_texture.cpp. Each
// texture covers kPeriod texture units and every noise lattice below repeats a
// whole number of cells over that span, so the bake tiles seamlessly. To keep
// those periods whole, octaves use the integer matrix (2, -1; 1, 2) instead of
// the reference's rotation by 1.656/1.242, and a few scale constants are rounded
// (2.3 -> 2.25, .8 -> .75, 1.6 -> 1.5). The look matches; the values do not.
namespace vecto::core {
namespace {

constexpr int kPeriod = int(kPaintTexturePeriod);
constexpr int kBakeSize = int(kPaintTexturePeriod * kPaintTextureDensity);

float fract(float x) { return x - std::floor(x); }
float hash_round(float x, float y) {
  float a = fract(x * .1031f), b = fract(y * .1031f), c = fract(x * .1031f);
  const float d = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f);
  a += d; b += d; c += d;
  return fract((a + b) * c);
}
float hash(float x, float y) {
  const float first = hash_round(x, y);
  return hash_round(y + first * 57.31f, x - first * 31.7f);
}
float wrap(float v, float period) { return v - period * std::floor(v / period); }
// Smooth value noise whose lattice repeats every px by py cells.
float value_noise(float x, float y, float seed, float px, float py) {
  const float ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
  const float x0 = wrap(ix, px) + seed + 213.7f, x1 = wrap(ix + 1, px) + seed + 213.7f;
  const float y0 = wrap(iy, py) + 71.3f, y1 = wrap(iy + 1, py) + 71.3f;
  const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  return std::lerp(std::lerp(hash(x0, y0), hash(x1, y0), sx), std::lerp(hash(x0, y1), hash(x1, y1), sx), sy);
}
// The integer octave matrix maps whole periods to whole periods, so every
// octave repeats on the same lattice period.
float fbm(float x, float y, float seed, float period) {
  float value = 0, amplitude = 1, total = 0;
  for (int octave = 0; octave < 4; ++octave) {
    value += amplitude * value_noise(x, y, seed + float(octave) * 19.1f, period, period);
    total += amplitude; amplitude *= .5f;
    const float rx = 2 * x - y + 17.3f, ry = x + 2 * y + 9.1f;
    x = rx; y = ry;
  }
  return value / total;
}
float streaks(float x, float y, float seed, float px, float py) {
  float value = 0, amplitude = 1, total = 0;
  for (int octave = 0; octave < 3; ++octave) {
    value += amplitude * value_noise(x + float(octave) * 17.3f, y + float(octave) * 9.1f, seed + float(octave) * 19.1f, px, py);
    total += amplitude; amplitude *= .5f; x *= 2; y *= 2; px *= 2; py *= 2;
  }
  return value / total;
}
void warp(float& x, float& y, float seed, float amount, float period) {
  const float wx = fbm(x * .5f + 5.2f, y * .5f + 1.3f, seed + 41, period * .5f) - .5f;
  const float wy = fbm(x * .5f + 1.7f, y * .5f + 9.2f, seed + 43, period * .5f) - .5f;
  x += amount * wx; y += amount * wy;
}
float cellular(float x, float y, float seed, float period) {
  const float ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
  float nearest = 8;
  for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
    const float cx = wrap(ix + float(i), period) + seed + 213.7f, cy = wrap(iy + float(j), period) + 71.3f;
    const float px = float(i) + hash(cx, cy) - fx, py = float(j) + hash(cx + 19.19f, cy + 7.73f) - fy;
    const float size = .45f + .9f * hash(cx + 3.3f, cy + 5.9f);
    nearest = std::min(nearest, std::sqrt(px * px + py * py) / size);
  }
  return nearest;
}
// Paper tooth height at lattice scale `k` (x and y are texture units).
float tooth(float s, float t, float k, float seed) {
  float x = s * k, y = t * k;
  const float period = k * kPeriod;
  warp(x, y, seed, .6f, period);
  return .55f * cellular(x, y, seed, period) +
         .3f * cellular(x * 2.25f + 7.1f, y * 2.25f + 3.7f, seed + 5, period * 2.25f) +
         .15f * fbm(x * 6, y * 6, seed + 9, period * 6);
}

// Edge- and pressure-dependent kinds bake their height; the rest bake their value.
float bake_value(BrushTexture kind, bool aux, float s, float t) {
  constexpr float p = kPeriod;
  switch (kind) {
    case BrushTexture::chalk: return tooth(s, t, 7, 0);
    case BrushTexture::charcoal: return .75f * tooth(s, t, 5, 0) + .25f * streaks(s * .75f, t * 9, 3, .75f * p, 9 * p);
    case BrushTexture::soft: {
      float x = s, y = t;
      warp(x, y, 0, 1.2f, p);
      return .5f + .5f * fbm(x * 6, y * 6, 0, 6 * p);
    }
    case BrushTexture::dry: {
      float x = s, y = t;
      warp(x, y, 0, .25f, p);
      return paint_smooth(.3f, .7f, streaks(x * 2.5f, y * 24, 0, 2.5f * p, 24 * p)) *
             (.55f + .45f * paint_smooth(.15f, .45f, tooth(s, t, 6, 11)));
    }
    case BrushTexture::watercolor: {
      float x = s * 1.5f, y = t * 1.5f;
      warp(x, y, 0, 1.4f, 1.5f * p);
      const float n = fbm(x, y, 0, 1.5f * p);
      const float granules = .75f + .25f * paint_smooth(0.f, .3f, cellular(s * 18, t * 18, 7, 18 * p));
      return (.35f + .65f * n * n) * granules;
    }
    case BrushTexture::crayon:
      if (aux) return .07f * (2 * fbm(s * .75f + 3.1f, t * .75f + 1.7f, 77, .75f * p) - 1);
      return tooth(s, t, 7, 0) - .12f * (1 - paint_smooth(.08f, .22f, cellular(s * 1.5f + 9.3f, t * 1.5f + 2.1f, 81, 1.5f * p)));
    default: return paint_smooth(.12f, .5f, tooth(s, t, 9, 0));
  }
}

// Quantizes float texels into a source with a 2x2 box-filtered mip chain.
// Procedural values are normalized to their own range; images keep 0..1.
std::shared_ptr<const PaintTextureSource> make_source(std::vector<float> values, int width, int height, double period,
                                                      bool normalize = true) {
  auto source = std::make_shared<PaintTextureSource>();
  source->period = period;
  const auto [low, high] = normalize ? std::ranges::minmax(values) : std::ranges::min_max_result<float>{0.F, 1.F};
  source->low = low;
  source->high = high > low ? high : low + 1e-6F;
  const float range = source->high - source->low;
  for (;;) {
    auto& level = source->levels.emplace_back();
    level.width = width; level.height = height;
    level.scale_x = width / period; level.scale_y = height / period;
    level.texels.resize(values.size());
    for (std::size_t i = 0; i < values.size(); ++i)
      level.texels[i] = std::uint16_t(std::clamp((values[i] - source->low) / range, 0.F, 1.F) * 65535.F + .5F);
    if (width <= 4 || height <= 4) break;
    const int w = width / 2, h = height / 2;
    std::vector<float> next(std::size_t(w) * std::size_t(h));
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const auto at = [&](int dx, int dy) { return values[std::size_t(2 * y + dy) * std::size_t(width) + std::size_t(2 * x + dx)]; };
        next[std::size_t(y) * std::size_t(w) + std::size_t(x)] = .25F * (at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1));
      }
    values = std::move(next);
    width = w; height = h;
  }
  return source;
}

std::shared_ptr<const PaintTextureSource> bake_procedural(BrushTexture kind, bool aux) {
  constexpr int n = kBakeSize;
  std::vector<float> values(std::size_t(n) * n);
  constexpr float step = float(kPeriod) / n;
  // Short batches let concurrent strokes interleave on the shared lanes.
  constexpr int rows = 32;
  for (int first = 0; first < n; first += rows)
    paint_stroke_parallel(rows, std::size_t(rows) * n * 64, [&](std::size_t row) {
      const int y = first + int(row);
      for (int x = 0; x < n; ++x)
        values[std::size_t(y) * n + std::size_t(x)] = bake_value(kind, aux, (float(x) + .5f) * step, (float(y) + .5f) * step);
    });
  return make_source(std::move(values), n, n, kPeriod);
}

std::shared_ptr<const PaintTextureSource> bake_image(const BrushTextureImage& image) {
  const int w = int(paint_image_texture_density(image)), h = int(std::bit_ceil(std::max(image.height, 4U)));
  std::vector<float> values(std::size_t(w) * std::size_t(h));
  // Resample to power-of-two dimensions with the reference's wrapping bilinear filter.
  const auto texel = [&](std::int64_t x, std::int64_t y) {
    const auto wrap_index = [](std::int64_t v, std::uint32_t size) { return std::size_t(((v % size) + size) % size); };
    return image.pixels[wrap_index(y, image.height) * image.width + wrap_index(x, image.width)] / 255.F;
  };
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const double fx = (x + .5) * image.width / w - .5, fy = (y + .5) * image.height / h - .5;
      const auto ix = std::int64_t(std::floor(fx)), iy = std::int64_t(std::floor(fy));
      const float tx = float(fx - double(ix)), ty = float(fy - double(iy));
      values[std::size_t(y) * std::size_t(w) + std::size_t(x)] =
          std::lerp(std::lerp(texel(ix, iy), texel(ix + 1, iy), tx), std::lerp(texel(ix, iy + 1), texel(ix + 1, iy + 1), tx), ty);
    }
  return make_source(std::move(values), w, h, 1, false);
}

std::mutex cache_mutex;

}  // namespace

PaintTextureFuture paint_procedural_texture(BrushTexture kind, bool aux) {
  static std::map<std::pair<BrushTexture, bool>, PaintTextureFuture> cache;
  std::lock_guard lock(cache_mutex);
  auto& entry = cache[{kind, aux}];
  if (!entry.valid()) entry = std::async(std::launch::async, [kind, aux] { return bake_procedural(kind, aux); }).share();
  return entry;
}

PaintTextureFuture paint_image_texture(const BrushTextureImage& image) {
  static std::map<std::uint64_t, PaintTextureFuture> cache;
  if (image.width == 0 || image.height == 0 || image.pixels.size() != std::size_t(image.width) * image.height) return {};
  const std::uint64_t key = image.pixels.hash() ^ (std::uint64_t(image.width) << 32U) ^ image.height;
  // Bakes hold 16-bit texels plus mips (up to ~11 MB for a 2048² image); a byte
  // budget keeps image edits from accumulating.
  static std::size_t bytes{};
  const std::size_t cost = std::size_t(paint_image_texture_density(image)) *
      std::bit_ceil(std::max(image.height, 4U)) * sizeof(std::uint16_t) * 4 / 3;
  std::lock_guard lock(cache_mutex);
  if (const auto found = cache.find(key); found != cache.end()) return found->second;
  if (bytes + cost > (96U << 20U)) { cache.clear(); bytes = 0; }
  bytes += cost;
  // Baked off the caller's thread, as procedural sources; the pixels are shared, so the copy is cheap.
  return cache[key] = std::async(std::launch::async, [image] { return bake_image(image); }).share();
}

}  // namespace vecto::core
