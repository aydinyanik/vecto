#pragma once
#include "vecto/core/resource_budget.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// A decoded 3D Gaussian Splatting capture (gaussian-splats.md section 4). Immutable,
// disposable cache: the document stores only the link, its identity and the authored
// properties. Records are packed in the renderer's static-buffer word layout so an
// upload copies them without repacking; no second full copy of the file is kept.
//
// Space: object space is the file's space (4.2). Centres, rotations, scales and the
// SH evaluation direction all live there.

// Base record, kSplatBaseWords 32-bit words per splat:
//   0-2  centre x, y, z (f32 bits)
//   3    rotation w | x << 16 (snorm16, normalised; a zero quaternion is identity)
//   4    rotation y | z << 16 (snorm16)
//   5    log scale x | log scale y << 16 (f16)
//   6    log scale z (f16) | opacity << 16 (unorm16, after the sigmoid)
//   7    SH degree 0 red | green << 16 (f16, raw f_dc)
//   8    SH degree 0 blue (f16) | 0 << 16
inline constexpr std::size_t kSplatBaseWords = 9;

// Number of SH coefficients above degree 0 per channel: 0, 3, 8, 15 or 24 (degree 0-4).
[[nodiscard]] constexpr std::size_t splat_rest_coefficients(unsigned degree) noexcept {
  return static_cast<std::size_t>((degree + 1) * (degree + 1)) - 1;
}

// Words per splat in the SH-rest buffer: 3 f16 values per coefficient, two per word,
// ordered coefficient-major (coefficient k holds red, green, blue at 3k..3k+2). The
// file's channel-major order is transposed at decode.
[[nodiscard]] constexpr std::size_t splat_rest_words(unsigned degree) noexcept {
  return (splat_rest_coefficients(degree) * 3 + 1) / 2;
}

// Spherical-beta colour lobes (Deformable Beta Splatting; gaussian-splats.md section 10,
// item 9), kSplatLobeWords words per lobe, decoded to render-ready values:
//   0  amplitude red | green << 16 (f16, softplus of the stored value, sharpness 10 ln 2)
//   1  amplitude blue | exponent << 16 (f16, 4 exp(beta))
//   2  axis x | axis y << 16 (snorm16, unit vector in object space)
//   3  axis z (snorm16) | 0 << 16
// Each lobe adds amplitude * max(dot(d, axis), 0)^exponent to the clamped SH colour,
// d being the unit camera-to-splat direction in object space.
inline constexpr std::size_t kSplatLobeWords = 4;
inline constexpr unsigned kSplatMaximumLobes = 8;

struct GaussianSplatBounds final {
  std::array<float, 3> minimum{};
  std::array<float, 3> maximum{};
  friend bool operator==(const GaussianSplatBounds&, const GaussianSplatBounds&) = default;
};

// The colour space a file declares (5.4). Only glTF `KHR_gaussian_splatting` declares
// one; Input Color Space: Automatic assumes sRGB for the rest.
enum class GaussianSplatColorSpace : std::uint8_t { unspecified, srgb, linear };

struct GaussianSplatSource final {
  // Keep the decode reservation until every shared revision releases these buffers.
  // Its bounds-scratch allowance also covers the retained relighting normals.
  ResourceBudget::Lease reservation;
  std::string fingerprint;  // Lowercase SHA-256 hex of the file bytes.
  std::size_t count{};
  unsigned sh_degree{};     // 0..4, as stored in the file.
  unsigned lobes{};         // Spherical-beta lobes per splat, 0..kSplatMaximumLobes.
  // Trained with the antialiased (Mip-Splatting style) rasterizer: rendered with the
  // 0.1 px^2 filter and its opacity compensation instead of the classic 0.3 px^2.
  bool antialiased{};
  GaussianSplatColorSpace color_space{};
  std::vector<std::uint32_t> base;  // count * kSplatBaseWords
  std::vector<std::uint32_t> rest;  // count * splat_rest_words(sh_degree)
  std::vector<std::uint32_t> lobe_words;  // count * lobes * kSplatLobeWords
  // Relighting data (section 6, GS-004), derived from the records at decode
  // (derive_splat_relighting): the Exact normal per splat, octahedral snorm16 x | y << 16 in
  // object space and oriented consistently across neighbours (empty when not derived), and
  // the median linear luminance of the degree-0 colours read as sRGB and as Linear sRGB,
  // which Delight pulls toward. A file with a measured normal per point (nx ny nz, written by
  // Vecto's Dense Point Cloud) keeps those instead of the derived ones.
  std::vector<std::uint32_t> normals;
  float median_luminance_srgb{0.18F};
  float median_luminance_linear{0.18F};
  GaussianSplatBounds bounds;       // All centres.
  // 1st..99th percentile of centres per axis, so floaters do not inflate placement,
  // selection or framing (3.1).
  GaussianSplatBounds robust;
  // Set on a capture shown without its deleted points (without_deleted_splats): the file's whole
  // capture, which it keeps alive and which further deletions are counted against.
  std::shared_ptr<const GaussianSplatSource> origin;
};

// One splat decoded back from the packed record, for CPU references and tests.
struct GaussianSplat final {
  std::array<float, 3> centre{};
  std::array<float, 3> scale{};     // Linear scale (exp of the stored log scale).
  std::array<float, 4> rotation{};  // w, x, y, z; unit length.
  float opacity{};
  std::array<float, 3> sh0{};       // Raw degree-0 coefficients.
};
struct GaussianSplatIntent;
[[nodiscard]] GaussianSplat splat_at(const GaussianSplatSource&, std::size_t index);
// Whether `settings` read `source`'s colours as sRGB (5.4): Automatic follows the colour space
// the file declares (only glTF declares one) and otherwise assumes sRGB, like untagged images.
[[nodiscard]] bool splat_capture_srgb(const GaussianSplatIntent& settings, const GaussianSplatSource& source) noexcept;
// Coefficient k (0-based, k < splat_rest_coefficients(sh_degree)) as red, green, blue.
[[nodiscard]] std::array<float, 3> splat_rest_at(const GaussianSplatSource&, std::size_t index,
                                                 std::size_t coefficient);

// A unit normal in the packed form of GaussianSplatSource::normals.
[[nodiscard]] std::uint32_t encode_splat_normal(const std::array<float, 3>& normal);
// The Exact normal of splat `index` (unit, object space); requires derived normals.
[[nodiscard]] std::array<float, 3> splat_normal_at(const GaussianSplatSource&, std::size_t index);
// Fills `normals` and the median luminances of a freshly decoded source (every loader calls
// it before returning). Normals are a principal-component normal of the nearest splat centres,
// propagated across the neighbour graph to one consistent side and seeded outward from the
// robust bounds' centre. Reserves its scratch from `budget`; honours `stop`.
void derive_splat_relighting(GaussianSplatSource&, const ResourceBudget& budget, std::stop_token stop);

struct GaussianSplatLobe final {
  std::array<float, 3> amplitude{};
  std::array<float, 3> axis{};
  float exponent{};
};
[[nodiscard]] GaussianSplatLobe splat_lobe_at(const GaussianSplatSource&, std::size_t index, unsigned lobe);

// `capture` without the splats `deleted` marks (gaussian-splats.md section 12): the capture
// itself when nothing is deleted or the mask was made for another file, otherwise a packed copy
// of the kept splats with its own fingerprint. The same capture and mask return the same object.
// The robust bounds stay the file's, so placement and the crop box do not move.
class SplatPointMask;
[[nodiscard]] std::shared_ptr<const GaussianSplatSource> without_deleted_splats(
    std::shared_ptr<const GaussianSplatSource> capture, const SplatPointMask& deleted);

// A file that cannot be a supported capture. The message names the problem.
class GaussianSplatRefused final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class GaussianSplatCancelled final : public std::runtime_error {
 public:
  GaussianSplatCancelled() : std::runtime_error("Gaussian Splat decode cancelled") {}
};

struct GaussianSplatLimits final {
  // The tiled renderer addresses records below 2^24 (trail records start there).
  std::size_t splats{16'000'000};
};

// Streams a 3DGS `.ply` (4.1, widened by section 10 item 9): binary little- or
// big-endian or ASCII, SH degree 0-4, optional spherical-beta lobes. Throws GaussianSplatRefused for
// unsupported or malformed files, GaussianSplatCancelled when `stop` is requested and
// ResourceLimit when the decoded buffers do not fit `budget`. `progress` receives the
// decoded fraction in [0, 1] from the decoding thread.
[[nodiscard]] std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_ply(
    const std::filesystem::path&, const ResourceBudget&, std::stop_token = {},
    GaussianSplatLimits = {}, const std::function<void(float)>& progress = {});

// The other capture formats (section 11, GS-002), with the same contract. `.ply` also
// reads the PlayCanvas/SuperSplat compressed layout. `.spz` (versions 1-4) is converted
// into the `.ply` space (4.2); `.splat` records are already in it.
[[nodiscard]] std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_spz(
    const std::filesystem::path&, const ResourceBudget&, std::stop_token = {},
    GaussianSplatLimits = {}, const std::function<void(float)>& progress = {});
[[nodiscard]] std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_splat(
    const std::filesystem::path&, const ResourceBudget&, std::stop_token = {},
    GaussianSplatLimits = {}, const std::function<void(float)>& progress = {});

// Any capture file by its extension: .ply, .spz or .splat.
[[nodiscard]] bool is_gaussian_splat_extension(std::string_view lowercase_extension) noexcept;
[[nodiscard]] std::shared_ptr<const GaussianSplatSource> load_gaussian_splat(
    const std::filesystem::path&, const ResourceBudget&, std::stop_token = {},
    GaussianSplatLimits = {}, const std::function<void(float)>& progress = {});

// One `KHR_gaussian_splatting` primitive of a glTF/GLB file, by the file's mesh and
// primitive indices. Streams only that primitive's accessors; centres stay in the mesh's
// glTF space (the reference hierarchy places them). The fingerprint covers the file's
// JSON and the primitive's bytes. Sets color_space from the extension's colorSpace.
[[nodiscard]] std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_gltf(
    const std::filesystem::path&, std::size_t mesh, std::size_t primitive, const ResourceBudget&,
    std::stop_token = {}, GaussianSplatLimits = {}, const std::function<void(float)>& progress = {});

}  // namespace vecto::core
