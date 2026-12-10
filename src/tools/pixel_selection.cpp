#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/work_pool.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "pixel_selection_contours.hpp"
#include "pixel_selection_distance.hpp"

#include <cmath>
#include <limits>
#include <mutex>
#include <stdexcept>

namespace vecto::core {
namespace {
std::size_t area(PixelRect r) { return std::size_t(r.width) * std::size_t(r.height); }
std::uint8_t byte(double value) { return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L)); }
}

struct PixelMask::Data {
  PixelRect bounds;
  std::vector<std::uint8_t> pixels;
  // Traced once, on first use (masks in a chain of operations never need one).
  mutable std::mutex contours_mutex;
  mutable bool contours_traced{};
  mutable std::shared_ptr<const PixelSelectionContours> contours;
};

void check_pixel_selection_work(PixelRect r, std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Selection canceled");
  constexpr int limit = kPaintTileCoordinateLimit * kPaintTileSize;
  if (r.width < 0 || r.height < 0 || std::abs(double(r.x)) > limit || std::abs(double(r.y)) > limit ||
      double(r.x) + r.width > limit || double(r.y) + r.height > limit || area(r) > kMaximumSelectionPixels)
    throw std::runtime_error("Selection exceeds the 64-million-pixel working limit; select a smaller region");
}

PixelRect pixel_rect(Rect r) {
  constexpr double limit = double(kPaintTileCoordinateLimit) * kPaintTileSize;
  if (!std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.width) || !std::isfinite(r.height) ||
      r.width < 0 || r.height < 0 || std::abs(r.x) > limit || std::abs(r.y) > limit ||
      r.x + r.width > limit || r.y + r.height > limit)
    throw std::runtime_error("Invalid pixel selection bounds");
  const int x = int(std::floor(r.x)), y = int(std::floor(r.y));
  PixelRect out{x, y, int(std::ceil(r.x + r.width)) - x, int(std::ceil(r.y + r.height)) - y};
  check_pixel_selection_work(out);
  return out;
}

PixelRect unite_pixel_rects(PixelRect a, PixelRect b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
  PixelRect out{x, y, std::max(a.x + a.width, b.x + b.width) - x,
                       std::max(a.y + a.height, b.y + b.height) - y};
  check_pixel_selection_work(out);
  return out;
}

PixelRect transformed_pixel_rect(PixelRect r, const AffineTransform& matrix) {
  const std::array<Point, 4> corners{{{double(r.x), double(r.y)}, {double(r.x + r.width), double(r.y)},
      {double(r.x + r.width), double(r.y + r.height)}, {double(r.x), double(r.y + r.height)}}};
  auto first = transform_point(matrix, corners.front());
  double x0 = first.x, x1 = first.x, y0 = first.y, y1 = first.y;
  for (auto p : corners) {
    p = transform_point(matrix, p);
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) throw std::runtime_error("Invalid selection transform");
    x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
  }
  return pixel_rect({x0, y0, x1 - x0, y1 - y0});
}

PixelMask::PixelMask(PixelRect bounds, std::vector<std::uint8_t> pixels, std::stop_token stop) {
  check_pixel_selection_work(bounds, stop);
  if (pixels.size() != area(bounds)) throw std::runtime_error("Invalid selection coverage");
  int x0 = bounds.width, y0 = bounds.height, x1 = -1, y1 = -1;
  for (int y = 0; y < bounds.height; ++y) {
    check_pixel_selection_work(bounds, stop);
    for (int x = 0; x < bounds.width; ++x) if (pixels[std::size_t(y) * bounds.width + x]) {
      x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = y;
    }
  }
  if (x1 < x0) return;
  auto data = std::make_shared<Data>();
  data->bounds = {bounds.x + x0, bounds.y + y0, x1 - x0 + 1, y1 - y0 + 1};
  if (data->bounds == bounds) data->pixels = std::move(pixels);
  else {
    data->pixels.resize(area(data->bounds));
    for (int y = y0; y <= y1; ++y)
      std::copy_n(pixels.begin() + std::ptrdiff_t(std::size_t(y) * bounds.width + x0), data->bounds.width,
                  data->pixels.begin() + std::ptrdiff_t(std::size_t(y - y0) * data->bounds.width));
  }
  data_ = data;
}

PixelRect PixelMask::bounds() const noexcept { return data_ ? data_->bounds : PixelRect{}; }
std::shared_ptr<const PixelSelectionContours> PixelMask::contours() const noexcept {
  if (!data_) return nullptr;
  const std::scoped_lock lock(data_->contours_mutex);
  if (!data_->contours_traced) {
    data_->contours_traced = true;
    try {
      data_->contours = build_pixel_selection_contours(data_->bounds, data_->pixels, {});
    } catch (const std::exception&) {
      data_->contours.reset();  // too complex to outline; the mask itself is intact
    }
  }
  return data_->contours;
}
std::span<const std::uint8_t> PixelMask::coverage() const noexcept {
  return data_ ? std::span<const std::uint8_t>(data_->pixels) : std::span<const std::uint8_t>{};
}
PixelMask PixelMask::translated(int dx, int dy) const {
  if (!data_ || (!dx && !dy)) return *this;
  auto data = std::make_shared<Data>();
  data->bounds = data_->bounds;
  data->pixels = data_->pixels;
  data->bounds.x += dx; data->bounds.y += dy;
  check_pixel_selection_work(data->bounds);
  const std::scoped_lock lock(data_->contours_mutex);
  data->contours_traced = data_->contours_traced;
  if (data_->contours) {
    auto contours = std::make_shared<PixelSelectionContours>(*data_->contours);
    contours->bounds.x += dx; contours->bounds.y += dy;
    for (auto& path : contours->paths) for (auto& point : path) { point.x += dx; point.y += dy; }
    data->contours = std::move(contours);
  }
  PixelMask moved;
  moved.data_ = std::move(data);
  return moved;
}
std::uint8_t PixelMask::at(std::int64_t x, std::int64_t y) const noexcept {
  if (!data_) return 0;
  const auto r = data_->bounds;
  if (x < r.x || y < r.y || x >= std::int64_t(r.x) + r.width || y >= std::int64_t(r.y) + r.height) return 0;
  return data_->pixels[std::size_t(y - r.y) * r.width + std::size_t(x - r.x)];
}
float PixelMask::sample(double x, double y, bool nearest) const noexcept {
  if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e9 || std::abs(y) > 1e9) return 0;
  if (nearest) return at(std::int64_t(std::floor(x)), std::int64_t(std::floor(y))) / 255.F;
  x -= .5; y -= .5;
  const auto ix = std::int64_t(std::floor(x)), iy = std::int64_t(std::floor(y));
  const float fx = float(x - double(ix)), fy = float(y - double(iy));
  return ((at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) +
          (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy) / 255.F;
}
bool operator==(const PixelMask& a, const PixelMask& b) noexcept {
  return a.data_ == b.data_ || (a.data_ && b.data_ && a.data_->bounds == b.data_->bounds && a.data_->pixels == b.data_->pixels);
}

PixelMask shape_pixel_selection(PixelSelectionShape shape, std::span<const Point> points, bool antialias, std::stop_token stop) {
  if (points.size() < 2) return {};
  double x0 = points.front().x, x1 = x0, y0 = points.front().y, y1 = y0;
  for (auto p : points) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) throw std::runtime_error("Invalid selection point");
    x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
  }
  const auto r = pixel_rect({x0, y0, x1 - x0, y1 - y0});
  if (r.empty()) return {};
  std::vector<std::uint8_t> pixels(area(r));
  const int samples = antialias ? 4 : 1;
  std::vector<double> crossings;
  std::vector<unsigned> row(std::size_t(r.width), 0);
  for (int y = 0; y < r.height; ++y) {
    check_pixel_selection_work(r, stop);
    std::fill(row.begin(), row.end(), 0);
    for (int sy = 0; sy < samples; ++sy) {
      const double py = r.y + y + (sy + .5) / samples;
      crossings.clear();
      if (shape == PixelSelectionShape::rectangle) {
        if (py >= y0 && py < y1) crossings = {x0, x1};
      } else if (shape == PixelSelectionShape::ellipse) {
        const double v = (py - (y0 + y1) * .5) / ((y1 - y0) * .5);
        if (std::abs(v) < 1) {
          const double half = (x1 - x0) * .5 * std::sqrt(1 - v * v), center = (x0 + x1) * .5;
          crossings = {center - half, center + half};
        }
      } else {
        for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
          const auto a = points[j], b = points[i];
          if ((a.y > py) != (b.y > py)) crossings.push_back(a.x + (py - a.y) * (b.x - a.x) / (b.y - a.y));
        }
        std::sort(crossings.begin(), crossings.end());
      }
      for (std::size_t i = 1; i < crossings.size(); i += 2) {
        const int first = std::max(0, int(std::floor(crossings[i - 1])) - r.x);
        const int last = std::min(r.width, int(std::ceil(crossings[i])) - r.x);
        for (int x = first; x < last; ++x) for (int sx = 0; sx < samples; ++sx) {
          const double px = r.x + x + (sx + .5) / samples;
          row[std::size_t(x)] += px >= crossings[i - 1] && px < crossings[i];
        }
      }
    }
    for (int x = 0; x < r.width; ++x) pixels[std::size_t(y) * r.width + x] = byte(row[std::size_t(x)] * 255.0 / (samples * samples));
  }
  return {r, std::move(pixels), stop};
}

PixelMask combine_pixel_selection(const PixelMask& a, const PixelMask& b, PixelSelectionCombine mode, std::stop_token stop) {
  if (mode == PixelSelectionCombine::replace) return b;
  const auto r = mode == PixelSelectionCombine::add ? unite_pixel_rects(a.bounds(), b.bounds()) : a.bounds();
  check_pixel_selection_work(r, stop);
  std::vector<std::uint8_t> pixels(area(r));
  for (int y = 0; y < r.height; ++y) {
    check_pixel_selection_work(r, stop);
    for (int x = 0; x < r.width; ++x) {
      const int av = a.at(r.x + x, r.y + y), bv = b.at(r.x + x, r.y + y);
      const int v = mode == PixelSelectionCombine::add ? std::max(av, bv)
          : mode == PixelSelectionCombine::subtract ? (av * (255 - bv) + 127) / 255 : std::min(av, bv);
      pixels[std::size_t(y) * r.width + x] = static_cast<std::uint8_t>(v);
    }
  }
  return {r, std::move(pixels), stop};
}

PixelMask refine_pixel_selection(const PixelMask& mask, PixelSelectionRefine kind, int radius, PixelRect domain, std::stop_token stop) {
  radius = std::clamp(radius, 0, kMaximumSelectionRefineRadius);
  if (kind != PixelSelectionRefine::invert) return detail::refine_by_distance(mask, kind, radius, domain, stop);
  const auto r = unite_pixel_rects(domain, mask.bounds());
  check_pixel_selection_work(r, stop);
  std::vector<std::uint8_t> pixels(area(r));
  for (int y = 0; y < r.height; ++y) {
    check_pixel_selection_work(r, stop);
    for (int x = 0; x < r.width; ++x)
      pixels[std::size_t(y) * r.width + x] = std::uint8_t(255 - mask.at(r.x + x, r.y + y));
  }
  return {r, std::move(pixels), stop};
}

PixelMask transform_pixel_mask(const PixelMask& mask, const AffineTransform& transform, bool nearest, std::stop_token stop) {
  const auto inv = inverse(transform);
  if (!inv) throw std::runtime_error("Selection transform cannot have zero scale");
  if (mask.empty()) return mask;
  const auto b = mask.bounds();
  const auto r = transformed_pixel_rect(b, transform);
  check_pixel_selection_work(r, stop);
  std::vector<std::uint8_t> pixels(area(r));
  constexpr int kBand = 32;
  const auto bands = std::size_t((r.height + kBand - 1) / kBand);
  parallel_work(bands, area(r), [&](std::size_t band) {
    if (stop.stop_requested()) return;
    for (int y = int(band) * kBand; y < std::min(r.height, int(band + 1) * kBand); ++y)
      for (int x = 0; x < r.width; ++x) {
        const auto p = transform_point(*inv, {r.x + x + .5, r.y + y + .5});
        pixels[std::size_t(y) * r.width + x] = byte(mask.sample(p.x, p.y, nearest) * 255);
      }
  });
  return {r, std::move(pixels), stop};
}
} // namespace vecto::core
