#include "particles_3d_splat_source.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/length_unit.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

namespace vecto::core {
namespace {
std::uint32_t word(double value) { return std::bit_cast<std::uint32_t>(static_cast<float>(value)); }
} // namespace

std::shared_ptr<const Particle3DShapeSource> particle_3d_splat_source(const Document& document,
    const Uuid& source, const SpatialMatrix& world, const std::shared_ptr<const Particle3DShapeSource>& previous) {
  const auto* image = document.raster.find_image(source);
  if (!image || !image->splat || !image->splat_source || image->splat_source->count == 0) return nullptr;
  const auto& settings = *image->splat;
  const auto& capture = *image->splat_source;
  std::vector<std::uint32_t> words(kParticleSplatHeaderWords);
  words[1] = 4;
  words[2] = static_cast<std::uint32_t>(capture.count);
  words[3] = settings.crop ? (settings.invert_crop ? 2U : 1U) : 0U;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    words[4 + axis] = word(settings.crop_center[axis] - 0.5 * settings.crop_size[axis]);
    words[7 + axis] = word(settings.crop_center[axis] + 0.5 * settings.crop_size[axis]);
  }
  words[10] = word(std::clamp(settings.min_opacity, 0.0, 100.0) / 100);
  words[11] = word(std::clamp(settings.opacity, 0.0, 100.0) / 100);
  words[12] = word(std::clamp(settings.size, 0.0, 400.0) / 100);
  // Max Splat Size as the display reads it (particles_3d_splats.cpp): world pixels over the
  // object's largest axis scale.
  const auto& m = world.m;
  double object_scale = 0;
  for (int column = 0; column < 3; ++column)
    object_scale = std::max(object_scale, std::hypot(m[column], m[4 + column], m[8 + column]));
  const double max_world = length_to_pixels(settings.max_size * 100, LengthUnit::centimeters);
  words[13] = word(settings.max_size > 0 && object_scale > 0 ? max_world / object_scale : 0.0);
  // Particles live in the working space (5.4): an sRGB capture's colour is linearised per
  // particle, the Scene Linear behaviour.
  words[14] = splat_capture_srgb(settings, capture) ? 1U : 0U;
  if (previous && previous->words == words) return previous;
  auto table = std::make_shared<Particle3DShapeSource>();
  table->words = std::move(words);
  std::uint64_t digest = 1469598103934665603ULL;
  for (const char c : capture.fingerprint) digest = (digest ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
  for (const auto value : table->words) digest = (digest ^ value) * 1099511628211ULL;
  table->digest = digest;
  return table;
}
} // namespace vecto::core
