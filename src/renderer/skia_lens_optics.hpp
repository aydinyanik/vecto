#pragma once
// The GPU form of the shared lens equation (TRACK-004; motion-tracking.md 12.2; core lens_model.hpp and
// the Lens Distortion effect's lens_distortion_mapping.cpp): one SkSL text, used by the Lens Distortion
// effect, the camera-lens redistortion of 3-D artwork (skia_camera_lens.cpp) and the camera solve's
// point cloud overlay. Prepend it to a program that uses it.
//
//   struct LensOptics { float3 k; float2 p; float influence; float outputScale; float fovTan; float fishNorm;
//                       int model; int projection; };   // model 0 polynomial, 1 fisheye; projection 0/1
//   struct Optical { float2 q; float4 j; };              // value and Jacobian (rows xx xy, yx yy)
//   Optical lensOptical(float2 p, LensOptics s);         // the effect-normalised forward mapping
//   bool lensRegular(Optical o);
//   bool lensSolve(float2 target, LensOptics s, out float2 q, out float4 jacobian);  // its inverse
//
// A camera lens (focal-normalised, lens_model.hpp) uses camera_lens_optics() below: with those values
// lensOptical(x).q is the raw normalised point d(x) of the ideal normalised point x.
#include "vecto/core/lens_distortion.hpp"
#include "vecto/core/lens_model.hpp"

namespace vecto::renderer::detail {
[[nodiscard]] const char* lens_optics_sksl() noexcept;
// The LensOptics values of a focal-normalised camera lens (lens_distortion_mapping.hpp's exact adapter:
// unit = focal, a 90-degree field-of-view normalisation, output scale and coefficients rescaled by the
// fisheye normalisation).
struct CameraLensOptics final {
  float k[3]{}, p[2]{};
  float output_scale{1}, fov_tan{1}, fish_norm{1};
  int model{}, projection{};
};
[[nodiscard]] CameraLensOptics camera_lens_optics(core::LensModelKind, const core::LensTerms&) noexcept;
} // namespace vecto::renderer::detail
