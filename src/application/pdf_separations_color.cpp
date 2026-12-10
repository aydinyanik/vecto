#include "pdf_separations_color.hpp"
#include "vecto/application/pdf_separations.hpp"
#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace vecto::application {
namespace separation_detail {
namespace {

constexpr int kRgbSize = 33;
constexpr int kCmykSize = 17;

float unit(double value) {
  return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

std::size_t rgb_index(int r, int g, int b) {
  return (static_cast<std::size_t>(b) * kRgbSize + static_cast<std::size_t>(g)) * kRgbSize +
         static_cast<std::size_t>(r);
}

std::size_t cmyk_index(const std::array<int, 4>& i) {
  std::size_t index = 0;
  for (int axis = 3; axis >= 0; --axis)
    index = index * kCmykSize + static_cast<std::size_t>(i[static_cast<std::size_t>(axis)]);
  return index;
}

// Grid cell and fraction of `value` on an axis of `size` points.
void locate(float value, int size, int& cell, float& fraction) {
  const float x = std::clamp(value, 0.0f, 1.0f) * static_cast<float>(size - 1);
  cell = std::min(static_cast<int>(x), size - 2);
  fraction = x - static_cast<float>(cell);
}

std::uint64_t identity(const core::CmykConverter* output) {
  return output ? output->cache_identity() : 0;
}

}  // namespace

RgbTable::RgbTable(core::ColorProfile profile, const core::CmykConverter* output) {
  const auto encoded = core::profile_color_space(profile, false);
  const double step = 1.0 / (kRgbSize - 1);
  values_.resize(static_cast<std::size_t>(kRgbSize) * kRgbSize * kRgbSize);
  for (int b = 0; b < kRgbSize; ++b)
    for (int g = 0; g < kRgbSize; ++g)
      for (int r = 0; r < kRgbSize; ++r) {
        const core::Color source{r * step, g * step, b * step, 1.0, encoded};
        const auto linear = core::color_in_space(source, core::ColorSpace::linear_srgb);
        const auto cmyk = output ? output->to_cmyk(linear)
                                 : core::color_math::uncalibrated_linear_srgb_to_cmyk(linear);
        values_[rgb_index(r, g, b)] = {unit(cmyk.red), unit(cmyk.green), unit(cmyk.blue), unit(cmyk.black)};
      }
}

std::array<float, 4> RgbTable::operator()(float r, float g, float b) const noexcept {
  int ri = 0, gi = 0, bi = 0;
  float rf = 0, gf = 0, bf = 0;
  locate(r, kRgbSize, ri, rf);
  locate(g, kRgbSize, gi, gf);
  locate(b, kRgbSize, bi, bf);
  std::array<float, 4> out{};
  for (int corner = 0; corner < 8; ++corner) {
    const int dr = corner & 1, dg = (corner >> 1) & 1, db = (corner >> 2) & 1;
    const float weight = (dr ? rf : 1 - rf) * (dg ? gf : 1 - gf) * (db ? bf : 1 - bf);
    const auto& v = values_[rgb_index(ri + dr, gi + dg, bi + db)];
    for (std::size_t k = 0; k < 4; ++k) out[k] += weight * v[k];
  }
  return out;
}

CmykDisplayTable::CmykDisplayTable(const core::CmykConverter* output) {
  const double step = 1.0 / (kCmykSize - 1);
  values_.resize(static_cast<std::size_t>(kCmykSize) * kCmykSize * kCmykSize * kCmykSize);
  std::array<int, 4> i{};
  for (i[3] = 0; i[3] < kCmykSize; ++i[3])
    for (i[2] = 0; i[2] < kCmykSize; ++i[2])
      for (i[1] = 0; i[1] < kCmykSize; ++i[1])
        for (i[0] = 0; i[0] < kCmykSize; ++i[0]) {
          const auto cmyk = core::cmyk_color(i[0] * step, i[1] * step, i[2] * step, i[3] * step);
          const auto rgb = output ? output->to_linear_srgb(cmyk)
                                  : core::color_math::uncalibrated_cmyk_to_linear_srgb(cmyk);
          values_[cmyk_index(i)] = {static_cast<float>(std::max(rgb.red, 0.0)),
                                    static_cast<float>(std::max(rgb.green, 0.0)),
                                    static_cast<float>(std::max(rgb.blue, 0.0))};
        }
}

std::array<float, 3> CmykDisplayTable::operator()(const std::array<float, 4>& cmyk) const noexcept {
  std::array<int, 4> cell{};
  std::array<float, 4> fraction{};
  for (std::size_t axis = 0; axis < 4; ++axis) locate(cmyk[axis], kCmykSize, cell[axis], fraction[axis]);
  std::array<float, 3> out{};
  for (int corner = 0; corner < 16; ++corner) {
    std::array<int, 4> at{};
    float weight = 1;
    for (std::size_t axis = 0; axis < 4; ++axis) {
      const int high = (corner >> axis) & 1;
      at[axis] = cell[axis] + high;
      weight *= high ? fraction[axis] : 1 - fraction[axis];
    }
    if (weight <= 0) continue;
    const auto& v = values_[cmyk_index(at)];
    for (std::size_t k = 0; k < 3; ++k) out[k] += weight * v[k];
  }
  return out;
}

std::shared_ptr<const RgbTable> rgb_table(core::ColorProfile profile, const core::CmykConverter* output) {
  static std::mutex mutex;
  static std::map<std::pair<std::uint64_t, int>, std::shared_ptr<const RgbTable>> tables;
  const std::pair key{identity(output), static_cast<int>(profile)};
  const std::lock_guard lock(mutex);
  if (const auto found = tables.find(key); found != tables.end()) return found->second;
  if (tables.size() >= 4) tables.clear();
  auto table = std::make_shared<const RgbTable>(profile, output);
  tables.emplace(key, table);
  return table;
}

std::shared_ptr<const CmykDisplayTable> cmyk_display_table(const core::CmykConverter* output) {
  static std::mutex mutex;
  static std::map<std::uint64_t, std::shared_ptr<const CmykDisplayTable>> tables;
  const auto key = identity(output);
  const std::lock_guard lock(mutex);
  if (const auto found = tables.find(key); found != tables.end()) return found->second;
  if (tables.size() >= 4) tables.clear();
  auto table = std::make_shared<const CmykDisplayTable>(output);
  tables.emplace(key, table);
  return table;
}

}  // namespace separation_detail

std::vector<std::array<float, 4>> separation_display(const SeparationPlates& plates,
                                                     std::span<const bool> visible,
                                                     const SeparationColor& color) {
  const std::size_t area = static_cast<std::size_t>(plates.width) * plates.height;
  if (visible.size() != plates.plates.size())
    throw std::runtime_error("Separation visibility does not match the plates");
  for (const auto& plate : plates.plates)
    if (plate.tint.size() != area) throw std::runtime_error("Separation plate has the wrong size");
  const auto table = separation_detail::cmyk_display_table(color.output.get());
  // Full-tint appearance of each visible spot; ink layers multiply (subtractive mixing).
  struct Spot final {
    const std::vector<std::uint8_t>* tint;
    std::array<float, 3> full;
  };
  std::vector<Spot> spots;
  std::array<const std::vector<std::uint8_t>*, 4> process{};
  for (std::size_t i = 0; i < plates.plates.size(); ++i) {
    if (!visible[i]) continue;
    const auto& plate = plates.plates[i];
    if (plate.process && i < 4) process[i] = &plate.tint;
    else spots.push_back({&plate.tint, (*table)(plate.appearance_cmyk)});
  }
  std::vector<std::array<float, 4>> pixels(area);
  const auto rows = [&](std::size_t first, std::size_t last) {
    for (std::size_t i = first * plates.width; i < last * plates.width; ++i) {
      std::array<float, 4> cmyk{};
      for (std::size_t k = 0; k < 4; ++k)
        if (process[k]) cmyk[k] = static_cast<float>((*process[k])[i]) / 255.0f;
      auto rgb = (*table)(cmyk);
      for (const auto& spot : spots) {
        const float t = static_cast<float>((*spot.tint)[i]) / 255.0f;
        if (t <= 0) continue;
        for (std::size_t k = 0; k < 3; ++k) rgb[k] *= 1 - t + t * spot.full[k];
      }
      pixels[i] = {rgb[0], rgb[1], rgb[2], 1.0f};
    }
  };
  const std::size_t workers = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
  const std::size_t chunk = (plates.height + workers - 1) / workers;
  {
    std::vector<std::jthread> threads;
    for (std::size_t first = 0; first < plates.height; first += chunk)
      threads.emplace_back(rows, first, std::min<std::size_t>(first + chunk, plates.height));
  }
  return pixels;
}

}  // namespace vecto::application
