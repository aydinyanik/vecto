#pragma once

#include "include/core/SkRefCnt.h"
#include <array>
#include <cstdint>
#include <vector>

class SkImage;
class SkSurface;

namespace vecto::renderer::spectral {
struct Vec2 { float x{}, y{}; };
using Float4 = std::array<float, 4>;
using Uint4 = std::array<std::uint32_t, 4>;
struct Curve { Vec2 p0, p1, p2, p3; Uint4 topology{}; };
struct Node { Vec2 lo, hi; std::int32_t curve{-1}; std::array<std::int32_t, 3> reserved{}; };
struct Light { Float4 origin{}, direction{}, color{}, pulse{}; }; // tail, length, fade, enabled
struct Segment { Vec2 a, b; Float4 color{}; Uint4 route{}; };
struct Parameters {
  Uint4 extent{}; // width, height, curves, BVH leaf count
  Uint4 samples{}; // lights, aperture endpoints, wavelengths, maximum segments
  Float4 optics{}; // reference IOR, dispersion, owner-local travel, self-hit epsilon
  Float4 coverage{}; // alpha threshold, use raster boundary, even-odd fill, mirror reflection
  Float4 to_pixel_x{}, to_pixel_y{}; // optical plane -> FX raster; x.w = local units/pixel
  Uint4 tiles{}; // tile columns, rows, input origin bottom-up, reserved
};
struct Frame {
  Parameters parameters;
  std::vector<Curve> curves;
  std::vector<Node> nodes;
  std::vector<Light> lights;
  std::vector<Float4> wavelengths; // normalized RGB; w = refractive index or signed reflective wavelength
};
static_assert(sizeof(Curve) == 48 && sizeof(Node) == 32 && sizeof(Light) == 64);
static_assert(sizeof(Segment) == 48 && sizeof(Parameters) == 112);

// GPU transport and filled beam rasterization; no image or geometry readback.
[[nodiscard]] bool compute(SkSurface&, const sk_sp<SkImage>& input, const Frame&);
} // namespace vecto::renderer::spectral
