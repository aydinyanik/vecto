// GAME-004: atlas rectangle packing, transparent-border trimming and the atlas pixel
// convention (docs/features/game-character-export.md "Atlas").
#include "vecto/application/game_character_export.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vecto::application {
namespace {

struct Box final {
  std::uint32_t x{}, y{}, width{}, height{};
};

bool contains(const Box& outer, const Box& inner) noexcept {
  return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.width <= outer.x + outer.width &&
      inner.y + inner.height <= outer.y + outer.height;
}

bool overlaps(const Box& a, const Box& b) noexcept {
  return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

// MaxRects free-space bookkeeping (Jylänki, "A Thousand Ways to Pack the Bin").
class MaxRects final {
 public:
  MaxRects(std::uint32_t width, std::uint32_t height) { free_.push_back({0, 0, width, height}); }

  // Best short side fit; returns false when nothing fits.
  bool insert(std::uint32_t width, std::uint32_t height, bool allow_rotation, Box& placed, bool& rotated) {
    std::uint64_t best_short = UINT64_MAX;
    std::uint64_t best_long = UINT64_MAX;
    bool found = false;
    for (const auto& space : free_) {
      for (int turn = 0; turn < (allow_rotation ? 2 : 1); ++turn) {
        const auto w = turn ? height : width;
        const auto h = turn ? width : height;
        if (w > space.width || h > space.height) continue;
        const std::uint64_t left_w = space.width - w;
        const std::uint64_t left_h = space.height - h;
        const auto short_side = std::min(left_w, left_h);
        const auto long_side = std::max(left_w, left_h);
        if (short_side < best_short || (short_side == best_short && long_side < best_long)) {
          best_short = short_side;
          best_long = long_side;
          placed = {space.x, space.y, w, h};
          rotated = turn == 1;
          found = true;
        }
      }
    }
    if (!found) return false;
    split(placed);
    return true;
  }

 private:
  void split(const Box& used) {
    std::vector<Box> next;
    next.reserve(free_.size() + 4);
    for (const auto& space : free_) {
      if (!overlaps(space, used)) {
        next.push_back(space);
        continue;
      }
      if (used.x > space.x) next.push_back({space.x, space.y, used.x - space.x, space.height});
      if (used.x + used.width < space.x + space.width)
        next.push_back({used.x + used.width, space.y, space.x + space.width - used.x - used.width, space.height});
      if (used.y > space.y) next.push_back({space.x, space.y, space.width, used.y - space.y});
      if (used.y + used.height < space.y + space.height)
        next.push_back({space.x, used.y + used.height, space.width, space.y + space.height - used.y - used.height});
    }
    // Drop free rectangles contained in another one.
    std::vector<Box> kept;
    kept.reserve(next.size());
    for (std::size_t i = 0; i < next.size(); ++i) {
      bool redundant = false;
      for (std::size_t j = 0; j < next.size() && !redundant; ++j) {
        if (i == j || !contains(next[j], next[i])) continue;
        // Identical rectangles: keep the first.
        redundant = !contains(next[i], next[j]) || j < i;
      }
      if (!redundant) kept.push_back(next[i]);
    }
    free_ = std::move(kept);
  }

  std::vector<Box> free_;
};

std::optional<std::vector<PackPlacement>> pack_page(std::span<const PackSize> sizes, const std::vector<std::size_t>& order,
                                                    const PackOptions& options, std::uint32_t width,
                                                    std::uint32_t height) {
  const auto pad = options.padding;
  if (width <= pad || height <= pad) return std::nullopt;
  MaxRects bins(width - pad, height - pad);
  std::vector<PackPlacement> placements(sizes.size());
  for (const auto index : order) {
    const auto margin = 2 * options.extrude + pad;
    Box placed;
    bool rotated{};
    if (!bins.insert(sizes[index].width + margin, sizes[index].height + margin, options.allow_rotation, placed,
                     rotated))
      return std::nullopt;
    placements[index] = {placed.x + pad + options.extrude, placed.y + pad + options.extrude, rotated};
  }
  return placements;
}

double srgb_encode(double linear) noexcept {
  return linear <= 0.0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
}

}  // namespace

PackResult pack_rectangles(std::span<const PackSize> sizes, const PackOptions& options) {
  PackResult result;
  std::vector<std::size_t> order(sizes.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  // Largest side first, then largest area: the usual MaxRects order.
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
    const auto side_a = std::max(sizes[a].width, sizes[a].height);
    const auto side_b = std::max(sizes[b].width, sizes[b].height);
    if (side_a != side_b) return side_a > side_b;
    return std::uint64_t(sizes[a].width) * sizes[a].height > std::uint64_t(sizes[b].width) * sizes[b].height;
  });
  const auto margin = 2ULL * options.extrude + options.padding;
  std::uint64_t area{};
  for (const auto& size : sizes) area += (size.width + margin) * (size.height + margin);
  // Candidate power-of-two pages, smallest area first; wide before tall at equal area.
  std::vector<std::pair<std::uint32_t, std::uint32_t>> pages;
  for (std::uint32_t w = 16; w <= options.max_size; w *= 2)
    for (std::uint32_t h = 16; h <= options.max_size; h *= 2) pages.emplace_back(w, h);
  std::ranges::stable_sort(pages, [](const auto& a, const auto& b) {
    const auto area_a = std::uint64_t(a.first) * a.second;
    const auto area_b = std::uint64_t(b.first) * b.second;
    if (area_a != area_b) return area_a < area_b;
    return a.first > b.first;
  });
  for (const auto& [width, height] : pages) {
    if (width <= options.padding || height <= options.padding) continue;
    if (std::uint64_t(width - options.padding) * (height - options.padding) < area) continue;
    if (auto placements = pack_page(sizes, order, options, width, height)) {
      result.fitted = true;
      result.width = width;
      result.height = height;
      result.placements = std::move(*placements);
      return result;
    }
  }
  return result;
}

// GAME-044: several pages when one page of at most `max_size` does not hold every size.
PackPagesResult pack_rectangle_pages(std::span<const PackSize> sizes, const PackOptions& options) {
  PackPagesResult result;
  auto single = pack_rectangles(sizes, options);
  if (single.fitted) {
    result.fitted = true;
    result.pages.push_back({single.width, single.height});
    result.placements = std::move(single.placements);
    result.page_of.assign(sizes.size(), 0);
    return result;
  }
  const auto pad = options.padding;
  const auto margin = 2 * options.extrude + pad;
  const auto edge = options.max_size;
  if (edge <= pad) return result;
  for (const auto& size : sizes) {
    // A picture larger than one page (turning it does not help on a square page).
    if (size.width + margin > edge - pad || size.height + margin > edge - pad) return result;
  }
  // The pack_rectangles order: largest side first, then largest area.
  std::vector<std::size_t> order(sizes.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
    const auto side_a = std::max(sizes[a].width, sizes[a].height);
    const auto side_b = std::max(sizes[b].width, sizes[b].height);
    if (side_a != side_b) return side_a > side_b;
    return std::uint64_t(sizes[a].width) * sizes[a].height > std::uint64_t(sizes[b].width) * sizes[b].height;
  });
  result.placements.resize(sizes.size());
  result.page_of.assign(sizes.size(), 0);
  std::vector<bool> placed(sizes.size());
  std::size_t left = sizes.size();
  std::vector<std::vector<std::size_t>> members;
  while (left > 0) {
    // Fill one full-size page: every size that still fits goes on it, in order.
    MaxRects bins(edge - pad, edge - pad);
    std::vector<std::size_t> page;
    for (const auto index : order) {
      if (placed[index]) continue;
      Box box;
      bool rotated{};
      if (!bins.insert(sizes[index].width + margin, sizes[index].height + margin, options.allow_rotation, box, rotated))
        continue;
      placed[index] = true;
      --left;
      page.push_back(index);
      result.placements[index] = {box.x + pad + options.extrude, box.y + pad + options.extrude, rotated};
      result.page_of[index] = static_cast<std::uint32_t>(members.size());
    }
    if (page.empty()) return {};
    members.push_back(std::move(page));
  }
  // Each page shrinks to the smallest power of two that holds its sizes.
  for (const auto& page : members) {
    std::vector<PackSize> subset;
    for (const auto index : page) subset.push_back(sizes[index]);
    const auto shrunk = pack_rectangles(subset, options);
    if (!shrunk.fitted) {
      result.pages.push_back({edge, edge});
      continue;
    }
    result.pages.push_back({shrunk.width, shrunk.height});
    for (std::size_t i = 0; i < page.size(); ++i) result.placements[page[i]] = shrunk.placements[i];
  }
  result.fitted = true;
  return result;
}

TrimRect trim_transparent(std::span<const std::uint8_t> rgba8, std::uint32_t width, std::uint32_t height) noexcept {
  std::uint32_t left = width, top = height, right = 0, bottom = 0;
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      if (rgba8[(std::size_t(y) * width + x) * 4 + 3] == 0) continue;
      left = std::min(left, x);
      top = std::min(top, y);
      right = std::max(right, x + 1);
      bottom = std::max(bottom, y + 1);
    }
  }
  if (right <= left || bottom <= top) return {};
  return {left, top, right - left, bottom - top};
}

std::array<std::uint8_t, 4> atlas_pixel(const std::array<float, 4>& premultiplied_linear) noexcept {
  const double alpha = std::clamp(static_cast<double>(premultiplied_linear[3]), 0.0, 1.0);
  const auto stored_alpha = static_cast<std::uint8_t>(std::lround(alpha * 255.0));
  if (!(alpha > 0) || stored_alpha == 0) return {0, 0, 0, 0};
  std::array<std::uint8_t, 4> result{0, 0, 0, stored_alpha};
  const double coverage = stored_alpha / 255.0;
  for (std::size_t channel = 0; channel < 3; ++channel) {
    // Straight linear, encoded to sRGB, then multiplied by the stored alpha.
    const double straight = std::clamp(static_cast<double>(premultiplied_linear[channel]) / alpha, 0.0, 1.0);
    const double encoded = std::isfinite(straight) ? srgb_encode(straight) : 0.0;
    result[channel] = static_cast<std::uint8_t>(std::lround(std::clamp(encoded * coverage, 0.0, 1.0) * 255.0));
  }
  return result;
}

std::vector<std::uint8_t> atlas_pixels(std::span<const std::array<float, 4>> premultiplied_linear) {
  std::vector<std::uint8_t> result(premultiplied_linear.size() * 4);
  for (std::size_t i = 0; i < premultiplied_linear.size(); ++i) {
    const auto pixel = atlas_pixel(premultiplied_linear[i]);
    std::copy(pixel.begin(), pixel.end(), result.begin() + std::ptrdiff_t(i * 4));
  }
  return result;
}

}  // namespace vecto::application
