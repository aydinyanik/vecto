#include "vecto/core/cryptomatte.hpp"

#include "vecto/core/half_float.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace vecto::core {
namespace {

constexpr std::uint16_t kHalfOne = 0x3C00;

std::uint32_t rotate_left(std::uint32_t value, int bits) noexcept {
  return (value << bits) | (value >> (32 - bits));
}

// A deterministic, well spread display color for an id, in linear light.
HalfPixel id_color(std::uint32_t id) noexcept {
  // Hash the id again so neighbouring ids get unrelated hues.
  std::uint32_t h = id * 0x9E3779B1U;
  h ^= h >> 15;
  h *= 0x85EBCA77U;
  h ^= h >> 13;
  const double hue = double(h & 0xFFFFU) / 65536.0 * 6.0;
  const double saturation = 0.55 + double((h >> 16) & 0xFFU) / 255.0 * 0.35;
  const double value = 0.6 + double((h >> 24) & 0xFFU) / 255.0 * 0.4;
  const int sector = int(hue) % 6;
  const double fraction = hue - std::floor(hue);
  const double p = value * (1.0 - saturation);
  const double q = value * (1.0 - saturation * fraction);
  const double t = value * (1.0 - saturation * (1.0 - fraction));
  double rgb[3]{};
  switch (sector) {
    case 0: rgb[0] = value; rgb[1] = t; rgb[2] = p; break;
    case 1: rgb[0] = q; rgb[1] = value; rgb[2] = p; break;
    case 2: rgb[0] = p; rgb[1] = value; rgb[2] = t; break;
    case 3: rgb[0] = p; rgb[1] = q; rgb[2] = value; break;
    case 4: rgb[0] = t; rgb[1] = p; rgb[2] = value; break;
    default: rgb[0] = value; rgb[1] = p; rgb[2] = q; break;
  }
  HalfPixel pixel{0, 0, 0, kHalfOne};
  for (int c = 0; c < 3; ++c) {
    // The hues are chosen in display (sRGB-encoded) terms.
    const double encoded = rgb[c];
    const double linear = encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
    pixel[std::size_t(c)] = float_to_half(float(linear));
  }
  return pixel;
}

}  // namespace

std::uint32_t cryptomatte_murmur3(std::string_view name) noexcept {
  constexpr std::uint32_t c1 = 0xCC9E2D51U;
  constexpr std::uint32_t c2 = 0x1B873593U;
  const auto* bytes = reinterpret_cast<const unsigned char*>(name.data());
  const std::size_t length = name.size();
  std::uint32_t hash = 0;
  const std::size_t blocks = length / 4;
  for (std::size_t block = 0; block < blocks; ++block) {
    const auto* at = bytes + block * 4;
    std::uint32_t k = std::uint32_t(at[0]) | std::uint32_t(at[1]) << 8 | std::uint32_t(at[2]) << 16 |
                      std::uint32_t(at[3]) << 24;
    k *= c1;
    k = rotate_left(k, 15);
    k *= c2;
    hash ^= k;
    hash = rotate_left(hash, 13);
    hash = hash * 5 + 0xE6546B64U;
  }
  const auto* tail = bytes + blocks * 4;
  std::uint32_t k = 0;
  switch (length & 3U) {
    case 3: k ^= std::uint32_t(tail[2]) << 16; [[fallthrough]];
    case 2: k ^= std::uint32_t(tail[1]) << 8; [[fallthrough]];
    case 1:
      k ^= std::uint32_t(tail[0]);
      k *= c1;
      k = rotate_left(k, 15);
      k *= c2;
      hash ^= k;
      break;
    default: break;
  }
  hash ^= std::uint32_t(length);
  hash ^= hash >> 16;
  hash *= 0x85EBCA6BU;
  hash ^= hash >> 13;
  hash *= 0xC2B2AE35U;
  hash ^= hash >> 16;
  return hash;
}

std::uint32_t cryptomatte_id(std::string_view name) noexcept {
  auto hash = cryptomatte_murmur3(name);
  const auto exponent = (hash >> 23) & 0xFFU;
  if (exponent == 0 || exponent == 0xFF) hash ^= 1U << 23;
  return hash;
}

std::string cryptomatte_id_text(std::uint32_t id) {
  char text[16]{};
  std::snprintf(text, sizeof(text), "<%08x>", id);
  return text;
}

std::optional<std::uint32_t> parse_cryptomatte_id_text(std::string_view text) noexcept {
  if (text.size() != 10 || text.front() != '<' || text.back() != '>') return std::nullopt;
  std::uint32_t id{};
  const auto digits = text.substr(1, 8);
  const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id, 16);
  if (error != std::errc{} || end != digits.data() + digits.size()) return std::nullopt;
  return id;
}

std::string cryptomatte_matte_text(std::span<const std::string> mattes) {
  std::string text;
  for (const auto& name : mattes) {
    if (!text.empty()) text += ", ";
    for (const char c : name) {
      if (c == ',' || c == '\\') text += '\\';
      text += c;
    }
  }
  return text;
}

std::vector<std::string> parse_cryptomatte_matte_text(std::string_view text) {
  std::vector<std::string> mattes;
  std::string name;
  bool escaped = false;
  const auto finish = [&] {
    const auto first = name.find_first_not_of(" \t");
    const auto last = name.find_last_not_of(" \t");
    if (first != std::string::npos) {
      auto trimmed = name.substr(first, last - first + 1);
      if (std::ranges::find(mattes, trimmed) == mattes.end()) mattes.push_back(std::move(trimmed));
    }
    name.clear();
  };
  for (const char c : text) {
    if (escaped) { name += c; escaped = false; continue; }
    if (c == '\\') { escaped = true; continue; }
    if (c == ',' || c == '\n') { finish(); continue; }
    name += c;
  }
  finish();
  return mattes;
}

std::size_t CryptomatteData::byte_size() const noexcept {
  std::size_t bytes = ids.size() * sizeof(std::uint32_t);
  for (const auto& rank : ranks) bytes += rank.size() * sizeof(std::uint32_t);
  for (const auto& [name, id] : manifest) bytes += name.size() + sizeof(id);
  return bytes;
}

std::uint16_t CryptomatteData::index_of(std::uint32_t id) const noexcept {
  if (ids.size() < 2) return 0;
  const auto found = std::lower_bound(ids.begin() + 1, ids.end(), id);
  return found != ids.end() && *found == id ? std::uint16_t(found - ids.begin()) : std::uint16_t{0};
}

std::string CryptomatteData::name_of(std::uint32_t id) const {
  const auto found = std::ranges::find(manifest, id, &std::pair<std::string, std::uint32_t>::second);
  return found != manifest.end() ? found->first : cryptomatte_id_text(id);
}

std::optional<std::uint32_t> CryptomatteData::pick(std::uint32_t x, std::uint32_t y) const noexcept {
  if (x >= width || y >= height) return std::nullopt;
  const auto at = std::size_t(y) * width + x;
  std::uint32_t best{};
  std::uint16_t index{};
  for (const auto& rank : ranks) {
    const auto entry = rank[at];
    const auto coverage = entry >> 16;
    if (coverage > best && (entry & 0xFFFFU)) {
      best = coverage;
      index = std::uint16_t(entry & 0xFFFFU);
    }
  }
  if (!index || index >= ids.size()) return std::nullopt;
  return ids[index];
}

bool cryptomatte_wildcard_match(std::string_view pattern, std::string_view name) noexcept {
  std::size_t p = 0, n = 0, star = std::string_view::npos, resume = 0;
  while (n < name.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) { ++p; ++n; continue; }
    if (p < pattern.size() && pattern[p] == '*') { star = p++; resume = n; continue; }
    if (star == std::string_view::npos) return false;
    p = star + 1;
    n = ++resume;
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

std::vector<std::uint32_t> cryptomatte_ids(const CryptomatteData& data, std::span<const std::string> mattes) {
  std::vector<std::uint32_t> ids;
  for (const auto& matte : mattes) {
    if (matte.find_first_of("*?") != std::string::npos) {
      for (const auto& [name, id] : data.manifest)
        if (cryptomatte_wildcard_match(matte, name)) ids.push_back(id);
      continue;
    }
    if (const auto id = parse_cryptomatte_id_text(matte)) { ids.push_back(*id); continue; }
    const auto entry = std::ranges::lower_bound(data.manifest, matte, {}, &std::pair<std::string, std::uint32_t>::first);
    ids.push_back(entry != data.manifest.end() && entry->first == matte ? entry->second : cryptomatte_id(matte));
  }
  std::ranges::sort(ids);
  ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  return ids;
}

CryptomatteImage::CryptomatteImage(std::shared_ptr<const CryptomatteData> data, std::vector<HalfPixel> lut)
    : data_(std::move(data)), lut_(std::move(lut)) {
  if (!data_ || lut_.size() != data_->ids.size())
    throw std::invalid_argument("A Cryptomatte image needs one table entry per id");
}

std::size_t CryptomatteImage::byte_size() const noexcept {
  return data_->byte_size() + lut_.size() * sizeof(HalfPixel);
}

std::shared_ptr<const ImagePixels> CryptomatteImage::cpu_pixels() const {
  auto pixels = std::make_shared<ImagePixels>();
  const auto& data = *data_;
  pixels->width = pixels->source_width = data.width;
  pixels->height = pixels->source_height = data.height;
  pixels->full_width = int(data.width);
  pixels->full_height = int(data.height);
  pixels->half_rgba.resize(std::size_t(data.width) * data.height);
  std::vector<std::array<float, 4>> table(lut_.size());
  for (std::size_t n = 0; n < lut_.size(); ++n)
    for (std::size_t c = 0; c < 4; ++c) table[n][c] = half_to_float(lut_[n][c]);
  auto* out = pixels->half_rgba.data();
  parallel_work(data.height, std::size_t(data.width) * data.height * std::max<std::size_t>(1, data.ranks.size()),
      [&](std::size_t row) {
        for (std::size_t x = 0; x < data.width; ++x) {
          const auto at = row * data.width + x;
          std::array<float, 4> sum{};
          for (const auto& rank : data.ranks) {
            const auto entry = rank[at];
            const float coverage = float(entry >> 16) / 65535.0F;
            const auto& color = table[entry & 0xFFFFU];
            for (std::size_t c = 0; c < 4; ++c) sum[c] += color[c] * coverage;
          }
          out[at] = {float_to_half(sum[0]), float_to_half(sum[1]), float_to_half(sum[2]),
                     float_to_half(std::clamp(sum[3], 0.0F, 1.0F))};
        }
      });
  return pixels;
}

std::shared_ptr<const CryptomatteImage> cryptomatte_matte(std::shared_ptr<const CryptomatteData> data,
                                                         std::span<const std::uint32_t> ids) {
  if (!data) return {};
  std::vector<HalfPixel> lut(data->ids.size(), HalfPixel{});
  for (const auto id : ids)
    if (const auto index = data->index_of(id)) lut[index] = {kHalfOne, kHalfOne, kHalfOne, kHalfOne};
  return std::make_shared<const CryptomatteImage>(std::move(data), std::move(lut));
}

std::shared_ptr<const CryptomatteImage> cryptomatte_display(std::shared_ptr<const CryptomatteData> data,
                                                           std::span<const std::uint32_t> ids) {
  if (!data) return {};
  std::vector<HalfPixel> lut(data->ids.size(), HalfPixel{});
  // About 30% of the color as displayed (sRGB-encoded): matted objects stand out clearly.
  constexpr float kDimmed = 0.08F;
  for (std::size_t n = 1; n < data->ids.size(); ++n) {
    lut[n] = id_color(data->ids[n]);
    if (std::ranges::binary_search(ids, data->ids[n])) continue;
    for (std::size_t c = 0; c < 3; ++c) lut[n][c] = float_to_half(half_to_float(lut[n][c]) * kDimmed);
  }
  return std::make_shared<const CryptomatteImage>(std::move(data), std::move(lut));
}

std::shared_ptr<const CryptomatteImage> cryptomatte_colors(std::shared_ptr<const CryptomatteData> data) {
  if (!data) return {};
  std::vector<HalfPixel> lut(data->ids.size(), HalfPixel{});
  for (std::size_t n = 1; n < data->ids.size(); ++n) lut[n] = id_color(data->ids[n]);
  return std::make_shared<const CryptomatteImage>(std::move(data), std::move(lut));
}

std::shared_ptr<const ImagePixels> cryptomatte_pixels(const ImagePixels& layout,
                                                     std::shared_ptr<const CryptomatteImage> image) {
  auto pixels = std::make_shared<ImagePixels>();
  pixels->width = layout.width; pixels->height = layout.height;
  pixels->source_width = layout.source_width; pixels->source_height = layout.source_height;
  pixels->orientation = layout.orientation;
  pixels->data_x = layout.data_x; pixels->data_y = layout.data_y;
  pixels->full_x = layout.full_x; pixels->full_y = layout.full_y;
  pixels->full_width = layout.full_width; pixels->full_height = layout.full_height;
  pixels->status = layout.status; pixels->interpretation = layout.interpretation;
  pixels->pixel_aspect_num = layout.pixel_aspect_num; pixels->pixel_aspect_den = layout.pixel_aspect_den;
  pixels->external = std::move(image);
  return pixels;
}

const CryptomatteImage* cryptomatte_image(const ImagePixels& pixels) noexcept {
  return dynamic_cast<const CryptomatteImage*>(pixels.external.get());
}

}  // namespace vecto::core
