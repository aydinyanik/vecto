#pragma once

#include "vecto/core/paint_layer.hpp"

#include <array>

namespace vecto::core::paint_pigment {

// This model's constants for GPU ports, per 10 nm band (380--750 nm): the seven
// reflectance bases (white, cyan, magenta, yellow, red, green, blue) and the
// linear-sRGB and luminance (Y) weights that integrate a reflectance spectrum.
struct SpectralTables final {
  std::array<std::array<float, 7>, 38> bases{};
  std::array<std::array<float, 4>, 38> rgb_luminance{};
  float minimum_reflectance{};
};
[[nodiscard]] const SpectralTables& spectral_tables() noexcept;

// Transient reflectance reconstruction, never document or tile storage. Inputs
// and outputs are linear-sRGB premultiplied RGBA; alpha is paint coverage.
struct Sample final {
  PaintPixel rgba{};
  std::array<float, 3> color{};
  std::array<float, 38> absorption{};
  float luminance{};
};

// One per parallel band/row: bounded exact-input reuse for nearby pixels, with no
// shared mutable cache, quantization, allocation or thread-local state. The 512
// slots cost 26 KiB per active mixer, independent of stroke length or canvas size.
class Mixer final {
 public:
  [[nodiscard]] PaintPixel mix(const float* a, const float* b, float amount) noexcept;
  // Four adjacent RGBA pixels; b is one pixel when fixed_second is true.
  // Inputs are read before output is written, so in-place spans are supported.
  void mix_four(const float* a, const float* b, float amount, float* out, bool fixed_second = false) noexcept;
  // Eight adjacent pixels: exactly two mix_four calls (pixels 0-3, then 4-7),
  // run eight lanes wide where the CPU has AVX2.
  void mix_eight(const float* a, const float* b, float amount, float* out, bool fixed_second = false) noexcept;

 private:
  struct Result {
    PaintPixel a{}, b{}, value{};
    float amount{-1};
  };
  std::array<Result, 512> results_{};
  Sample a_;
  std::array<Sample, 2> b_;
  Result last_;
  std::size_t next_b_{};
  [[nodiscard]] Sample& prepare_second(const PaintPixel& pixel) noexcept;
};

// Coverage-weighted pigment pooling for Dull carry and Mix Softening. Reduction
// order is fixed by the caller, independent of the worker scheduling.
class Average final {
 public:
  void add(const float* pixel, double weight) noexcept;
  void add_four(const float* pixels, const double* weights) noexcept;
  // Exactly add_four of pixels 0-3, then of pixels 4-7.
  void add_eight(const float* pixels, const double* weights) noexcept;
  void add(const Average& other) noexcept;
  [[nodiscard]] PaintPixel color() const noexcept;

 private:
  void add_spectra(const float* pixels, const double* weights, const float* absorption, std::size_t stride,
                   const float* luminance) noexcept;
  Sample sample_;
  std::array<double, 38> absorption_{};
  std::array<float, 3> first_{};
  double weight_{}, alpha_{}, concentration_{};
  bool uniform_{true};
};

}  // namespace vecto::core::paint_pigment
