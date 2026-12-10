#include "vecto/application/asset_palette.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace vecto::application {
namespace {
double distance(core::Color a, core::Color b) {
  return std::hypot(a.red - b.red, a.green - b.green, a.blue - b.blue);
}
}
AssetPalette extract_asset_palette(std::span<const std::uint8_t> rgba) {
  struct Bin { double red{}, green{}, blue{}, weight{}; };
  std::vector<Bin> bins(32768);
  double coverage{};
  for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
    const double alpha = rgba[i + 3] / 255.0;
    if (alpha == 0) continue;
    auto& bin = bins[(rgba[i] >> 3) * 1024 + (rgba[i + 1] >> 3) * 32 + (rgba[i + 2] >> 3)];
    bin.red += rgba[i] * alpha; bin.green += rgba[i + 1] * alpha; bin.blue += rgba[i + 2] * alpha;
    bin.weight += alpha; coverage += alpha;
  }
  AssetPalette result;
  if (coverage == 0) return result;
  std::vector<std::size_t> order(bins.size());
  std::iota(order.begin(), order.end(), 0);
  std::ranges::sort(order, [&](auto a, auto b) {
    return bins[a].weight == bins[b].weight ? a < b : bins[a].weight > bins[b].weight;
  });
  // Merge nearby bins into deterministic perceptual clusters. Retain minor colors
  // down to 0.5% coverage without treating antialiased edge noise as new swatches.
  for (const auto index : order) {
    const auto& bin = bins[index];
    if (bin.weight == 0) break;
    const core::Color color{bin.red / (255 * bin.weight), bin.green / (255 * bin.weight),
        bin.blue / (255 * bin.weight), 1, core::ColorSpace::srgb};
    const auto lab = core::color_in_space(color, core::ColorSpace::cie_lab_d50);
    auto nearby = std::ranges::find_if(result.colors, [&](const auto& sample) { return distance(sample.lab, lab) < 10; });
    if (nearby != result.colors.end()) nearby->weight += bin.weight / coverage;
    else if (result.colors.size() < 8) result.colors.push_back({color, lab, bin.weight / coverage});
  }
  std::erase_if(result.colors, [](const auto& value) { return value.weight < .005; });
  std::stable_sort(result.colors.begin(), result.colors.end(), [](const auto& a, const auto& b) { return a.weight > b.weight; });
  return result;
}
bool asset_palette_matches(const AssetColorFilter& filter, const AssetPalette* palette) {
  if (filter.colors.empty()) return true;
  if (!palette) return false;
  if (palette->recolorable && filter.include_recolorable) return true;
  const auto matches = [&](core::Color color) {
    const auto lab = core::color_in_space(color, core::ColorSpace::cie_lab_d50);
    const auto count = filter.dominant ? std::min<std::size_t>(1, palette->colors.size()) : palette->colors.size();
    for (std::size_t i = 0; i < count; ++i)
      if (distance(lab, palette->colors[i].lab) <= std::clamp(filter.tolerance, 0.0, 100.0)) return true;
    return false;
  };
  return filter.all ? std::ranges::all_of(filter.colors, matches) : std::ranges::any_of(filter.colors, matches);
}
}  // namespace vecto::application
