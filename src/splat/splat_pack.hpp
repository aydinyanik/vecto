#pragma once
// Packs decoded splats into the static-buffer words of GaussianSplatSource
// (gaussian-splats.md 4.3). Every capture format decodes through these helpers, so the
// renderer sees one layout whatever the file was.
#include "vecto/core/gaussian_splat_source.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::core::splat_pack {

[[nodiscard]] std::uint16_t snorm16(float value);
[[nodiscard]] float from_snorm16(std::uint16_t bits);
[[nodiscard]] std::uint16_t unorm16(float value);

[[nodiscard]] inline std::uint32_t pack(std::uint16_t low, std::uint16_t high) {
  return static_cast<std::uint32_t>(low) | (static_cast<std::uint32_t>(high) << 16);
}

[[nodiscard]] inline std::uint16_t low_half(std::uint32_t word) {
  return static_cast<std::uint16_t>(word & 0xffffU);
}

[[nodiscard]] inline std::uint16_t high_half(std::uint32_t word) {
  return static_cast<std::uint16_t>(word >> 16);
}

// One splat in object space, before packing.
struct SplatValues final {
  std::array<float, 3> centre{};
  std::array<float, 3> log_scale{};
  std::array<float, 4> rotation{1, 0, 0, 0};  // w, x, y, z; any length (zero is identity).
  float opacity{};                            // Linear, after the sigmoid.
  std::array<float, 3> dc{};                  // Raw SH degree-0 coefficients.
};

// Refuses non-finite values naming the splat, normalises the rotation and writes the
// base record of splat `index`.
void write_base(GaussianSplatSource&, std::size_t index, const SplatValues&);

// Writes the SH-rest words of splat `index` from coefficient-major values: coefficient k
// holds red, green, blue at 3k..3k+2 (splat_rest_words). Refuses non-finite values.
void write_rest(GaussianSplatSource&, std::size_t index, std::span<const float> coefficient_major);

// Sizes the source's buffers for `count` splats of `degree`, after reserving their bytes
// (plus the bounds scratch) from `budget`. Throws ResourceLimit when they do not fit.
// The caller retains the returned lease in source.reservation for the source lifetime.
[[nodiscard]] ResourceBudget::Lease allocate(GaussianSplatSource&, std::size_t count, unsigned degree,
                                             unsigned lobes, const ResourceBudget& budget);

// Collects centres and fills the full and robust (1st..99th percentile) bounds.
class Bounds final {
 public:
  explicit Bounds(std::size_t count);
  void add(const std::array<float, 3>& centre);
  void finish(GaussianSplatSource&);

 private:
  std::array<std::vector<float>, 3> axes_;
};

// Fills the bounds from the centres already packed in the base words.
void finish_bounds_from_base(GaussianSplatSource&);

}  // namespace vecto::core::splat_pack
