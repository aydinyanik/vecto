#include "splat_pack.hpp"

#include "vecto/core/half_float.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>

namespace vecto::core::splat_pack {
namespace {

[[noreturn]] void non_finite(std::size_t index) {
  throw GaussianSplatRefused("Splat " + std::to_string(index) + " has a non-finite value");
}

template <class Values>
bool finite(const Values& values) {
  return std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); });
}

}  // namespace

std::uint16_t snorm16(float value) {
  const auto scaled = std::lround(std::clamp(value, -1.0F, 1.0F) * 32767.0F);
  return static_cast<std::uint16_t>(static_cast<std::int16_t>(scaled));
}

float from_snorm16(std::uint16_t bits) {
  return std::max(static_cast<float>(static_cast<std::int16_t>(bits)) / 32767.0F, -1.0F);
}

std::uint16_t unorm16(float value) {
  return static_cast<std::uint16_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 65535.0F));
}

void write_base(GaussianSplatSource& source, std::size_t index, const SplatValues& splat) {
  if (!finite(splat.centre) || !finite(splat.log_scale) || !finite(splat.rotation) ||
      !std::isfinite(splat.opacity) || !finite(splat.dc)) {
    non_finite(index);
  }
  auto rotation = splat.rotation;
  const double length = std::sqrt(
      double(rotation[0]) * rotation[0] +
      double(rotation[1]) * rotation[1] +
      double(rotation[2]) * rotation[2] +
      double(rotation[3]) * rotation[3]);
  if (length > 0.0) {
    for (auto& component : rotation) {
      component = static_cast<float>(double(component) / length);
    }
  } else {
    rotation = {1, 0, 0, 0};
  }

  auto* base = source.base.data() + index * kSplatBaseWords;
  base[0] = std::bit_cast<std::uint32_t>(splat.centre[0]);
  base[1] = std::bit_cast<std::uint32_t>(splat.centre[1]);
  base[2] = std::bit_cast<std::uint32_t>(splat.centre[2]);
  base[3] = pack(snorm16(rotation[0]), snorm16(rotation[1]));
  base[4] = pack(snorm16(rotation[2]), snorm16(rotation[3]));
  base[5] = pack(float_to_half(splat.log_scale[0]), float_to_half(splat.log_scale[1]));
  base[6] = pack(float_to_half(splat.log_scale[2]), unorm16(splat.opacity));
  base[7] = pack(float_to_half(splat.dc[0]), float_to_half(splat.dc[1]));
  base[8] = pack(float_to_half(splat.dc[2]), 0);
}

void write_rest(GaussianSplatSource& source, std::size_t index, std::span<const float> coefficient_major) {
  const std::size_t words = splat_rest_words(source.sh_degree);
  auto* rest = source.rest.data() + index * words;
  const auto half = [&](std::size_t at) -> std::uint16_t {
    if (at >= coefficient_major.size()) return 0;
    const float value = coefficient_major[at];
    if (!std::isfinite(value)) non_finite(index);
    return float_to_half(value);
  };
  for (std::size_t word = 0; word < words; ++word) rest[word] = pack(half(word * 2), half(word * 2 + 1));
}

ResourceBudget::Lease allocate(GaussianSplatSource& source, std::size_t count, unsigned degree, unsigned lobes,
                               const ResourceBudget& budget) {
  const std::size_t rest_words = splat_rest_words(degree);
  const std::size_t lobe_words = lobes * kSplatLobeWords;
  const std::size_t decoded_bytes =
      count * ((kSplatBaseWords + rest_words + lobe_words) * sizeof(std::uint32_t) + 3 * sizeof(float));
  auto lease = budget.reserve(decoded_bytes, "Gaussian Splat decode");
  source.count = count;
  source.sh_degree = degree;
  source.lobes = lobes;
  source.base.resize(count * kSplatBaseWords);
  source.rest.resize(count * rest_words);
  source.lobe_words.resize(count * lobe_words);
  return lease;
}

Bounds::Bounds(std::size_t count) {
  for (auto& axis : axes_) axis.reserve(count);
}

void Bounds::add(const std::array<float, 3>& centre) {
  for (int axis = 0; axis < 3; ++axis) axes_[axis].push_back(centre[axis]);
}

void Bounds::finish(GaussianSplatSource& source) {
  const std::size_t n = axes_[0].size();
  if (n == 0) return;
  const auto low = static_cast<std::size_t>(std::floor(0.01 * static_cast<double>(n - 1)));
  const auto high = static_cast<std::size_t>(std::ceil(0.99 * static_cast<double>(n - 1)));
  for (int axis = 0; axis < 3; ++axis) {
    auto& values = axes_[axis];
    const auto [minimum, maximum] = std::minmax_element(values.begin(), values.end());
    source.bounds.minimum[axis] = *minimum;
    source.bounds.maximum[axis] = *maximum;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(low), values.end());
    source.robust.minimum[axis] = values[low];
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(high), values.end());
    source.robust.maximum[axis] = values[high];
    values.clear();
    values.shrink_to_fit();
  }
}

void finish_bounds_from_base(GaussianSplatSource& source) {
  Bounds bounds(source.count);
  for (std::size_t i = 0; i < source.count; ++i) {
    const auto* base = source.base.data() + i * kSplatBaseWords;
    bounds.add({std::bit_cast<float>(base[0]), std::bit_cast<float>(base[1]), std::bit_cast<float>(base[2])});
  }
  bounds.finish(source);
}

}  // namespace vecto::core::splat_pack
