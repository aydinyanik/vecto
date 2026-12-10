#include "vecto/core/lens_flare_textures.hpp"
#include "lens_flare_texture_canvas.hpp"

#include <algorithm>
#include <cmath>
#include <system_error>
#include <thread>

namespace vecto::core {
namespace lens_flare_texture {
Canvas::Canvas(std::int32_t size, std::int32_t channels, std::int32_t seed)
    : size_(size), channels_(channels), variant_((std::uint32_t(seed) - 1u) * 7919u),
      values_(std::size_t(size) * std::size_t(size) * std::size_t(channels), 0.) {}

void Canvas::rows(std::int32_t count, const void* context, void (*run)(const void*, std::int32_t, std::int32_t)) {
  // Small canvases (thumbnails) stay on the calling thread.
  const auto hardware = std::max(1u, std::thread::hardware_concurrency());
  const auto workers = std::int32_t(std::min<unsigned>({8u, hardware, unsigned(std::max(1, count / 64))}));
  if (workers <= 1) {
    run(context, 0, count);
    return;
  }
  std::vector<std::jthread> threads;
  threads.reserve(std::size_t(workers - 1));
  const std::int32_t band = (count + workers - 1) / workers;
  std::int32_t started_end = std::min(count, band);
  for (std::int32_t worker = 1; worker < workers; ++worker) {
    const std::int32_t first = std::min(count, worker * band);
    const std::int32_t end = std::min(count, first + band);
    try {
      threads.emplace_back([=] { run(context, first, end); });
      started_end = end;
    } catch (const std::system_error&) {
      break;
    }
  }
  run(context, 0, std::min(count, band));
  if (started_end < count) run(context, started_end, count);
  for (auto& thread : threads) thread.join();
}

std::vector<std::uint8_t> Canvas::encode_radiance() const {
  double peak = 1e-9;
  for (const double value : values_) peak = std::max(peak, value);
  std::vector<std::uint8_t> bytes(std::size_t(size_) * std::size_t(size_) * 4U, 255);
  for (std::size_t pixel = 0; pixel < std::size_t(size_) * std::size_t(size_); ++pixel)
    for (std::size_t channel = 0; channel < 3; ++channel) {
      const double value = std::max(0., values_[pixel * 3 + channel] / peak);
      bytes[pixel * 4 + channel] = std::uint8_t(std::lround(std::sqrt(std::min(value, 1.)) * 255.));
    }
  return bytes;
}

std::vector<std::uint8_t> Canvas::encode_mask() const {
  std::vector<std::uint8_t> bytes(values_.size());
  for (std::size_t pixel = 0; pixel < values_.size(); ++pixel)
    bytes[pixel] = std::uint8_t(std::lround(clamp01(values_[pixel]) * 255.));
  return bytes;
}
} // namespace lens_flare_texture

LensFlareTexturePixels generate_lens_flare_optical_texture(std::size_t index, std::int32_t size) {
  if (index >= kLensFlareOpticalTextures) return {};
  size = std::clamp(size, 16, 2048);
  lens_flare_texture::Canvas canvas(size, 3);
  lens_flare_texture::draw_optical_texture(index, canvas);
  return {size, size, 4, canvas.encode_radiance()};
}

LensFlareTexturePixels generate_lens_flare_surface_texture(LensFlareSurface surface, std::int32_t size,
                                                           std::int32_t seed) {
  if (std::size_t(surface) >= kLensFlareSurfaces) return {};
  size = std::clamp(size, 16, 2048);
  lens_flare_texture::Canvas canvas(size, 1, seed);
  lens_flare_texture::draw_surface_texture(surface, canvas);
  return {size, size, 1, canvas.encode_mask()};
}
} // namespace vecto::core
