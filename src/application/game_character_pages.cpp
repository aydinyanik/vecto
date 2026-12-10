// GAME-044: atlas Sizes, pages of at most the Page Size, and Alpha Straight with edge bleed
// (vecto/application/game_character_pages.hpp, runtime/spec/format.md section 21).
#include "vecto/application/game_character_pages.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

namespace vecto::application {
namespace {

// Texels of a length at a Size `ratio` times the main Size (main lengths are multiples of the
// grid, so this is exact).
std::uint32_t at_ratio(std::uint32_t main_texels, double ratio) {
  return static_cast<std::uint32_t>(std::llround(static_cast<double>(main_texels) * ratio));
}

std::vector<GameCharacterRegion*> regions_of(GameCharacterAtlas& atlas) {
  std::vector<GameCharacterRegion*> regions;
  for (auto& region : atlas.regions) regions.push_back(&region);
  for (auto& sequence : atlas.sequences)
    for (auto& region : sequence.regions) regions.push_back(&region);
  return regions;
}

// Writes a picture at (x, y) with `extrude` repeated edge texels around it (the GAME-004 copy).
void put_picture(std::vector<std::uint8_t>& page, std::uint32_t page_width, std::span<const std::uint8_t> pixels,
                 std::uint32_t width, std::uint32_t height, std::uint32_t x, std::uint32_t y, std::uint32_t extrude) {
  if (width == 0 || height == 0) return;
  const auto e = static_cast<std::int64_t>(extrude);
  for (std::int64_t row = -e; row < std::int64_t(height) + e; ++row) {
    for (std::int64_t column = -e; column < std::int64_t(width) + e; ++column) {
      const auto sx = static_cast<std::size_t>(std::clamp<std::int64_t>(column, 0, std::int64_t(width) - 1));
      const auto sy = static_cast<std::size_t>(std::clamp<std::int64_t>(row, 0, std::int64_t(height) - 1));
      const auto px = static_cast<std::size_t>(std::int64_t(x) + column);
      const auto py = static_cast<std::size_t>(std::int64_t(y) + row);
      std::memcpy(page.data() + (py * page_width + px) * 4, pixels.data() + (sy * width + sx) * 4, 4);
    }
  }
}

std::uint32_t extrude_of(const core::GameCharacterIntent& settings) { return settings.padding >= 2 ? 1 : 0; }

std::string factor_text(double factor) {
  if (factor == 0.5) return "0.5";
  return factor == 2.0 ? "2" : "1";
}

}  // namespace

std::vector<GameCharacterAtlasSize> game_character_atlas_sizes(const core::GameCharacterIntent& settings) {
  const double main = core::game_character_main_size(settings);
  std::vector<GameCharacterAtlasSize> sizes{GameCharacterAtlasSize{main, 1.0, {}}};
  for (const auto bit : {core::kGameCharacterSizeHalf, core::kGameCharacterSizeOne, core::kGameCharacterSizeDouble}) {
    const double factor = core::game_character_size_factor(bit);
    if ((settings.sizes & bit) != 0 && factor != main) sizes.push_back({factor, factor / main, {}});
  }
  return sizes;
}

std::uint32_t game_character_atlas_grid(const core::GameCharacterIntent& settings) {
  double smallest = core::game_character_main_size(settings);
  for (const auto& size : game_character_atlas_sizes(settings)) smallest = std::min(smallest, size.factor);
  return static_cast<std::uint32_t>(std::lround(core::game_character_main_size(settings) / smallest));
}

std::string lay_out_game_character_pages(GameCharacterAtlas& atlas, const GameCharacterPlan& plan) {
  const auto regions = regions_of(atlas);
  const auto grid = std::max<std::uint32_t>(atlas.grid, 1);
  double largest = 1;
  for (const auto& size : atlas.sizes) largest = std::max(largest, size.ratio);
  // Packing runs on the grid of the smallest Size; the largest Size's page stays within Page Size.
  const auto coarse_to_largest = static_cast<std::uint32_t>(std::lround(largest * grid));
  PackOptions options;
  options.padding = plan.settings.padding;
  options.extrude = extrude_of(plan.settings);
  options.max_size = plan.settings.page_size / coarse_to_largest;
  std::vector<PackSize> sizes;
  for (const auto* region : regions) sizes.push_back({region->width / grid, region->height / grid});
  const auto packing = pack_rectangle_pages(sizes, options);
  if (!packing.fitted) {
    std::string name = "A picture";
    const auto margin = 2 * options.extrude + options.padding;
    for (std::size_t i = 0; i < regions.size(); ++i) {
      if (sizes[i].width + margin + options.padding <= options.max_size &&
          sizes[i].height + margin + options.padding <= options.max_size)
        continue;
      if (regions[i]->part < plan.parts.size()) name = "‘" + plan.parts[regions[i]->part].name + "’";
      break;
    }
    return name + " is larger than one " + std::to_string(plan.settings.page_size) + "-pixel atlas page at the " +
           factor_text(atlas.sizes.empty() ? 1.0 : atlas.sizes.front().factor * largest) +
           "× Size. Raise Page Size or lower Atlas Scale.";
  }
  std::vector<GameCharacterAtlasPage> pages;
  for (const auto& page : packing.pages) {
    GameCharacterAtlasPage drawn{page.width * grid, page.height * grid, {}};
    drawn.rgba8.assign(std::size_t(drawn.width) * drawn.height * 4, 0);
    pages.push_back(std::move(drawn));
  }
  for (std::size_t i = 0; i < regions.size(); ++i) {
    auto& region = *regions[i];
    region.page = packing.page_of[i];
    region.x = packing.placements[i].x * grid;
    region.y = packing.placements[i].y * grid;
    auto& page = pages[region.page];
    if (!region.pixels.empty())
      put_picture(page.rgba8, page.width, region.pixels.front(), region.width, region.height, region.x, region.y,
                  options.extrude * grid);
  }
  atlas.width = pages.front().width;
  atlas.height = pages.front().height;
  atlas.rgba8 = std::move(pages.front().rgba8);
  atlas.more_pages.assign(std::make_move_iterator(pages.begin() + 1), std::make_move_iterator(pages.end()));
  return {};
}

void finish_game_character_pages(GameCharacterAtlas& atlas, const GameCharacterPlan& plan) {
  const auto grid = std::max<std::uint32_t>(atlas.grid, 1);
  const auto extrude = extrude_of(plan.settings);
  const auto regions = regions_of(atlas);
  const auto main_pages = game_character_main_page_count(atlas);
  for (std::size_t s = 1; s < atlas.sizes.size(); ++s) {
    auto& size = atlas.sizes[s];
    size.pages.clear();
    for (std::size_t p = 0; p < main_pages; ++p) {
      const auto main_width = p == 0 ? atlas.width : atlas.more_pages[p - 1].width;
      const auto main_height = p == 0 ? atlas.height : atlas.more_pages[p - 1].height;
      GameCharacterAtlasPage page{at_ratio(main_width, size.ratio), at_ratio(main_height, size.ratio), {}};
      page.rgba8.assign(std::size_t(page.width) * page.height * 4, 0);
      size.pages.push_back(std::move(page));
    }
    for (const auto* region : regions) {
      if (region->pixels.size() <= s) continue;
      auto& page = size.pages[region->page];
      put_picture(page.rgba8, page.width, region->pixels[s], at_ratio(region->width, size.ratio),
                  at_ratio(region->height, size.ratio), at_ratio(region->x, size.ratio), at_ratio(region->y, size.ratio),
                  at_ratio(extrude * grid, size.ratio));
    }
  }
  if (plan.settings.alpha != core::GameCharacterAlpha::straight) return;
  // Edge bleed reaches across the padding between pictures, in each page's own texels.
  const auto rings_at = [&](double ratio) {
    return std::clamp<std::uint32_t>(at_ratio(plan.settings.padding * grid, ratio), 1, 64);
  };
  atlas.rgba8 = straight_game_character_page(atlas.rgba8, atlas.width, atlas.height, rings_at(1));
  for (auto& page : atlas.more_pages) page.rgba8 = straight_game_character_page(page.rgba8, page.width, page.height, rings_at(1));
  for (std::size_t s = 1; s < atlas.sizes.size(); ++s)
    for (auto& page : atlas.sizes[s].pages)
      page.rgba8 = straight_game_character_page(page.rgba8, page.width, page.height, rings_at(atlas.sizes[s].ratio));
}

std::vector<std::uint8_t> straight_game_character_page(std::span<const std::uint8_t> premultiplied,
                                                       std::uint32_t width, std::uint32_t height,
                                                       std::uint32_t rings) {
  std::vector<std::uint8_t> out(premultiplied.begin(), premultiplied.end());
  const std::size_t count = std::size_t(width) * height;
  std::vector<std::uint8_t> filled(count);
  for (std::size_t i = 0; i < count; ++i) {
    auto* p = out.data() + i * 4;
    if (p[3] == 0) {
      p[0] = p[1] = p[2] = 0;
      continue;
    }
    filled[i] = 1;
    for (std::size_t c = 0; c < 3; ++c)
      p[c] = static_cast<std::uint8_t>(std::min<long>(255, std::lround(p[c] * 255.0 / p[3])));
  }
  const auto neighbours = [&](std::size_t i, auto&& visit) {
    const auto x = static_cast<std::int64_t>(i % width);
    const auto y = static_cast<std::int64_t>(i / width);
    for (std::int64_t dy = -1; dy <= 1; ++dy)
      for (std::int64_t dx = -1; dx <= 1; ++dx) {
        if (dx == 0 && dy == 0) continue;
        const auto nx = x + dx, ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= std::int64_t(width) || ny >= std::int64_t(height)) continue;
        visit(std::size_t(ny) * width + std::size_t(nx));
      }
  };
  // The first front: transparent texels next to a coloured one.
  std::vector<std::size_t> front;
  for (std::size_t i = 0; i < count; ++i) {
    if (filled[i]) continue;
    bool next_to = false;
    neighbours(i, [&](std::size_t n) { next_to = next_to || filled[n] != 0; });
    if (next_to) front.push_back(i);
  }
  for (std::uint32_t ring = 0; ring < rings && !front.empty(); ++ring) {
    // Every texel of a ring reads the colours before the ring (order-independent).
    std::vector<std::array<std::uint8_t, 3>> colours(front.size());
    for (std::size_t f = 0; f < front.size(); ++f) {
      std::array<std::uint32_t, 3> sum{};
      std::uint32_t taken = 0;
      neighbours(front[f], [&](std::size_t n) {
        if (!filled[n]) return;
        for (std::size_t c = 0; c < 3; ++c) sum[c] += out[n * 4 + c];
        ++taken;
      });
      for (std::size_t c = 0; c < 3; ++c)
        colours[f][c] = static_cast<std::uint8_t>(taken ? (sum[c] + taken / 2) / taken : 0);
    }
    for (std::size_t f = 0; f < front.size(); ++f) {
      std::memcpy(out.data() + front[f] * 4, colours[f].data(), 3);
      filled[front[f]] = 2;
    }
    std::vector<std::size_t> next;
    for (const auto i : front)
      neighbours(i, [&](std::size_t n) {
        if (filled[n] == 0) {
          filled[n] = 3;  // queued
          next.push_back(n);
        }
      });
    for (const auto n : next) filled[n] = 0;
    std::ranges::sort(next);
    front = std::move(next);
  }
  return out;
}

std::size_t game_character_main_page_count(const GameCharacterAtlas& atlas) noexcept {
  return 1 + atlas.more_pages.size();
}

std::vector<GameCharacterPageView> game_character_pages(const GameCharacterAtlas& atlas) {
  const double main = atlas.sizes.empty() ? 1.0 : atlas.sizes.front().factor;
  std::vector<GameCharacterPageView> pages{{atlas.width, atlas.height, atlas.rgba8, main, 0}};
  for (std::size_t p = 0; p < atlas.more_pages.size(); ++p) {
    const auto& page = atlas.more_pages[p];
    pages.push_back({page.width, page.height, page.rgba8, main, p + 1});
  }
  for (std::size_t s = 1; s < atlas.sizes.size(); ++s)
    for (std::size_t p = 0; p < atlas.sizes[s].pages.size(); ++p) {
      const auto& page = atlas.sizes[s].pages[p];
      pages.push_back({page.width, page.height, page.rgba8, atlas.sizes[s].factor, p});
    }
  return pages;
}

std::vector<std::string> game_character_page_names(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                                   std::string_view first) {
  const auto stem = first.substr(0, std::min(first.rfind('@'), first.size()));
  std::vector<std::string> names;
  for (const auto& view : game_character_pages(atlas)) {
    if (names.empty()) names.emplace_back(first);
    else names.push_back(game_character_page_file(stem, plan.settings.atlas_scale, view.factor, view.index));
  }
  return names;
}

void encode_game_character_page_files(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                      GameCharacterFiles& files, std::stop_token stop) {
  const bool straight = plan.settings.alpha == core::GameCharacterAlpha::straight;
  const auto names = game_character_page_names(plan, atlas, files.atlas_file);
  const auto views = game_character_pages(atlas);
  files.more_pages.clear();
  for (std::size_t p = 0; p < views.size(); ++p) {
    auto png = encode_game_character_page(views[p].width, views[p].height, views[p].rgba8, straight, stop);
    if (p == 0) files.png = std::move(png);
    else files.more_pages.push_back({names[p], std::move(png)});
  }
}

std::string game_character_page_stem(const GameCharacterPlan& plan) {
  return plan.settings.shared_atlas.empty() ? plan.name : plan.settings.shared_atlas;
}

std::string game_character_page_file(std::string_view stem, double atlas_scale, double factor, std::size_t index) {
  return std::string(stem) + "@" + game_character_number(atlas_scale * factor) + "x_" + std::to_string(index) +
         ".png";
}

}  // namespace vecto::application
