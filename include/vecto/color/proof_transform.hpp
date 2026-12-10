#pragma once
// ICC-004 printer soft proof: Vecto's working space -> printer/paper profile ->
// back to working, baked on a worker into a bounded 3D LUT that the presenter
// applies to working pixels BEFORE the monitor DisplayTransform (never after).
// Values only: no Qt, Skia or engine handles, and nothing here is authoritative
// document state or an export transform (exports never read a proof).
//
// Declared LUT domain and model (the GPU presenter and this CPU model are the same):
//   s_c = cbrt(clamp(working_c, kDomainMin, 1))            (signed cube root)
//   u_c = kZeroNode + s_c * kStepsPerUnit                  (0..N-1; working 0 and 1 are nodes)
//   node = trilinear(texels, u); proofed_c = node_c^3; out_of_gamut = node_a >= 0.5
// Each node stores the signed cube root of the LittleCMS proof of the node's working
// color (so in-gamut identity-like regions interpolate exactly), and in alpha the
// LittleCMS gamut-check flag (0 in gamut, 1 out) against the printer at the intent.
// Working values outside [kDomainMin, 1] (about -0.47..1 linear, which covers Display
// P3 and most of Adobe RGB) are clipped per channel first; above 1 the print shows
// paper white anyway. Paper white and black are exact nodes.
#include "vecto/color/icc.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace vecto::color {

// Maximum per-channel |LUT - CMM| over the qualification set, measured after the
// sign-mirrored sRGB encoding (a display-referred proxy; 8-bit code = 0.0039). The
// worst cases sit on the printer's gamut-clip folds; in-gamut regions are ~1e-3.
inline constexpr double kProofLutTolerance = 0.04;
// Distribution bounds over the unit-cube acceptance samples (tests), in the same units.
inline constexpr double kProofLutTolerance99 = 0.012, kProofLutToleranceMean = 0.002;
// GPU presenter (F16 atlas, float interpolation) against this CPU model, measured in
// display encoding after the monitor transform like kDisplayTransformTolerance.
inline constexpr double kProofGpuTolerance = 2e-3;

struct ProofSetupRequest final {
  std::shared_ptr<const icc::Profile> printer;
  icc::RenderingIntent intent{icc::RenderingIntent::relative_colorimetric};
  bool simulate_paper{}, simulate_ink{};
};

struct ProofLut final {
  static constexpr std::size_t kSize = 65;
  static constexpr std::size_t kZeroNode = 28;  // Node of working 0; node kSize - 1 is working 1.
  static constexpr float kStepsPerUnit = static_cast<float>(kSize - 1 - kZeroNode);  // In cube-root units.
  static constexpr float kCbrtMin = -static_cast<float>(kZeroNode) / kStepsPerUnit;
  static constexpr float kDomainMin = kCbrtMin * kCbrtMin * kCbrtMin, kDomainMax = 1.0F;
  std::string profile_sha256;  // Identity of the printer profile bytes.
  std::string description;     // Presentation only.
  std::string key;             // The adapter transform key (profile, intent, flags).
  // texels[(b * kSize + g) * kSize + r]: signed-cbrt proofed working RGB, gamut flag.
  std::vector<std::array<float, 4>> texels;
  double reference_error{};    // Measured at qualification (see kProofLutTolerance).

  // The tolerance metric: sign-mirrored sRGB encoding of both linear values.
  [[nodiscard]] static double encoded_error(double modeled, double reference) noexcept {
    const auto encode = [](double x) {
      const double a = std::abs(x), e = a <= 0.0031308 ? 12.92 * a : 1.055 * std::pow(a, 1 / 2.4) - 0.055;
      return x < 0 ? -e : e;
    };
    return std::abs(encode(modeled) - encode(reference));
  }

  [[nodiscard]] static float coordinate(float linear) noexcept {
    const float s = std::cbrt(std::min(std::max(linear, kDomainMin), kDomainMax));
    const float u = static_cast<float>(kZeroNode) + s * kStepsPerUnit;
    return std::min(std::max(u, 0.0F), static_cast<float>(kSize - 1));
  }
  // Node working value for grid index i (inverse of coordinate at the nodes).
  [[nodiscard]] static float node(std::size_t i) noexcept {
    const float s = (static_cast<float>(i) - static_cast<float>(kZeroNode)) / kStepsPerUnit;
    return s * s * s;
  }
  // Interpolated node value (signed-cbrt RGB and gamut flag) for a straight color.
  [[nodiscard]] std::array<float, 4> sample(const Pixel& straight) const noexcept {
    std::array<std::size_t, 3> base{};
    std::array<float, 3> t{};
    for (std::size_t c = 0; c < 3; ++c) {
      const float u = std::isfinite(straight[c]) ? coordinate(straight[c]) : 0.0F;
      base[c] = std::min(static_cast<std::size_t>(u), kSize - 2);
      t[c] = u - static_cast<float>(base[c]);
    }
    std::array<float, 4> result{};
    for (std::size_t corner = 0; corner < 8; ++corner) {
      const std::size_t dr = corner & 1, dg = (corner >> 1) & 1, db = (corner >> 2) & 1;
      const float weight = (dr ? t[0] : 1 - t[0]) * (dg ? t[1] : 1 - t[1]) * (db ? t[2] : 1 - t[2]);
      const auto& texel = texels[((base[2] + db) * kSize + base[1] + dg) * kSize + base[0] + dr];
      for (std::size_t c = 0; c < 4; ++c) result[c] += weight * texel[c];
    }
    return result;
  }
  // Straight working RGBA in, straight proofed working RGBA out; alpha is coverage.
  [[nodiscard]] Pixel apply(const Pixel& straight, bool* out_of_gamut = nullptr) const noexcept {
    const auto value = sample(straight);
    if (out_of_gamut) *out_of_gamut = value[3] >= 0.5F;
    return {value[0] * value[0] * value[0], value[1] * value[1] * value[1], value[2] * value[2] * value[2],
            straight[3]};
  }
};

struct ProofLutResult final {
  std::shared_ptr<const ProofLut> lut;  // Null: the proof is unresolved.
  std::string unsupported_reason;       // Set when lut is null.
};

// Worker thread only: compiles the proof through the ICC adapter (shared transform
// cache), bakes and qualifies the LUT against the direct CMM proof. Results are
// memoized by transform key in a small bounded cache.
[[nodiscard]] ProofLutResult compile_proof_lut(const ProofSetupRequest& request);

// Presenter view state: an optional proof LUT and gamut-warning overlay. The
// warning color is working linear RGB. Never document or export state.
struct ProofPresentation final {
  std::shared_ptr<const ProofLut> lut;  // Null: no proof and no gamut warning.
  bool proof_colors{true};  // False: unproofed colors (with the gamut warning only).
  bool gamut_warning{};
  std::array<float, 3> warning_color{0.2158F, 0.2158F, 0.2158F};  // sRGB 50% gray.
  friend bool operator==(const ProofPresentation&, const ProofPresentation&) = default;
};

}  // namespace vecto::color
