#include "vecto/core/brush_library.hpp"
#include "vecto/text/brush_assets.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <thread>

namespace vecto::core {
namespace {
struct BuiltinImages final {
  std::map<std::string, BrushTextureImage, std::less<>> images;
};
BuiltinImages decode_all() {
  const std::size_t count = vecto_brush_asset_count();
  std::vector<std::string> keys(count);
  std::vector<BrushTextureImage> images(count);
  for (std::size_t i = 0; i < count; ++i) {
    const std::uint8_t *key{}, *name{};
    std::size_t key_length{}, name_length{};
    if (!vecto_brush_asset_names(i, &key, &key_length, &name, &name_length)) continue;
    keys[i].assign(reinterpret_cast<const char*>(key), key_length);
    images[i].name.assign(reinterpret_cast<const char*>(name), name_length);
  }
  // Each mask decodes and hashes independently; split them across the cores.
  std::atomic<std::size_t> next{};
  const auto work = [&] {
    for (std::size_t i = next++; i < count; i = next++) {
      std::uint32_t width{}, height{};
      if (!vecto_brush_asset_size(i, &width, &height) || width == 0 || height == 0 ||
          width > kBrushTextureImageLimit || height > kBrushTextureImageLimit) continue;
      std::vector<std::uint8_t> pixels(std::size_t(width) * height);
      if (!vecto_brush_asset_decode(i, pixels.data(), pixels.size())) continue;
      images[i].width = width; images[i].height = height;
      images[i].pixels = std::move(pixels);
    }
  };
  const auto threads = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, count);
  std::vector<std::jthread> workers;
  for (std::size_t t = 1; t < threads; ++t) workers.emplace_back(work);
  work();
  workers.clear();
  BuiltinImages result;
  for (std::size_t i = 0; i < count; ++i)
    if (!images[i].pixels.empty()) result.images.emplace(std::move(keys[i]), std::move(images[i]));
  return result;
}
}  // namespace

const std::vector<BuiltinBrushImage>& builtin_brush_images() {
  static const std::vector<BuiltinBrushImage> images = [] {
    std::vector<BuiltinBrushImage> result;
    const std::size_t count = vecto_brush_asset_count();
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      const std::uint8_t *key{}, *name{};
      std::size_t key_length{}, name_length{};
      if (!vecto_brush_asset_names(i, &key, &key_length, &name, &name_length)) continue;
      BuiltinBrushImage image;
      image.key.assign(reinterpret_cast<const char*>(key), key_length);
      image.name.assign(reinterpret_cast<const char*>(name), name_length);
      image.category = image.key.substr(0, image.key.find('/'));
      image.grain = image.key.find("/grains/") != std::string::npos;
      result.push_back(std::move(image));
    }
    std::ranges::sort(result, {}, &BuiltinBrushImage::key);
    return result;
  }();
  return images;
}

const BrushTextureImage& builtin_brush_image(std::string_view key) {
  static const BuiltinImages table = decode_all();
  static const BrushTextureImage none;
  const auto found = table.images.find(key);
  return found == table.images.end() ? none : found->second;
}
}  // namespace vecto::core
