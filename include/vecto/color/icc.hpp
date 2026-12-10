#pragma once
// Narrow ICC adapter (LittleCMS 2 behind it). Values only: no engine, Skia or Qt
// handles cross this boundary, and nothing here is authoritative document state.
// One application-owned TransformRequest selects this route; callers must not also
// convert the same pixels through OCIO, OIIO or the analytic built-in path.
#include "vecto/color/processor.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::color::icc {

inline constexpr std::size_t kMaxProfileBytes = 4 * 1024 * 1024;
// Part of every transform/cache key; bump when adapter semantics change.
inline constexpr std::string_view kProcessorVersion = "lcms2.19-float-straight-v1";

enum class ProfileClass : std::uint8_t {
  input, display, output, color_space, abstract, device_link, named_color, unknown };
enum class ColorModel : std::uint8_t { rgb, gray, cmyk, lab, xyz, other };
enum class Pcs : std::uint8_t { xyz, lab };
enum class RenderingIntent : std::uint8_t {
  perceptual, relative_colorimetric, saturation, absolute_colorimetric };

// Parsed identity and capabilities of one ICC profile.
struct ProfileInfo final {
  std::string sha256;       // Lowercase hex over all bytes: the resource identity.
  std::string description;  // Presentation only; never used for identity.
  std::uint8_t version_major{}, version_minor{};
  ProfileClass profile_class{ProfileClass::unknown};
  ColorModel color_model{ColorModel::other};
  Pcs pcs{Pcs::xyz};
  bool matrix_trc{};    // rXYZ/gXYZ/bXYZ and rTRC/gTRC/bTRC are present.
  bool lut_to_pcs{};    // A2B0-2: a CMM prefers these over matrix/TRC (device -> PCS).
  bool lut_from_pcs{};  // B2A0-2 (PCS -> device).
  // Routes qualified in this build (see the ICC-003 contract in
  // docs/features/color-management-profiles.md). Empty reason when either holds.
  bool rgb_source{}, rgb_destination{};
  // ICC-005 CMYK raster routes: CMYK input, output, display or color-space profiles
  // with an A2B LUT (placed CMYK images), and output, display or color-space ones
  // with a B2A LUT (CMYK TIFF delivery). The reason is empty when any route holds.
  bool cmyk_source{}, cmyk_destination{};
  std::string unsupported_reason;
  // ICC-004 printer/paper proof target: an output, display or color-space profile
  // (CMYK, RGB or gray) usable in both directions (A2B and B2A LUTs, or matrix/TRC).
  bool proof_target{};
  std::string proof_unsupported_reason;  // Empty when proof_target holds.
};

// Throws std::runtime_error for malformed, oversized or non-v2/v4 profiles.
[[nodiscard]] ProfileInfo inspect(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::string sha256_hex(std::span<const std::uint8_t> bytes);
// Incremental SHA-256 over consecutive pieces (a file read in chunks); hex() equals
// sha256_hex of all the bytes and ends the hash.
class Sha256 final {
 public:
  void update(std::span<const std::uint8_t> bytes) noexcept;
  [[nodiscard]] std::string hex() noexcept;
 private:
  std::array<std::uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::array<std::uint8_t, 64> pending_{};
  std::size_t buffered_{};
  std::uint64_t length_{};
};

// An immutable validated profile: its bytes and their parsed identity.
struct Profile final {
  std::vector<std::uint8_t> bytes;
  ProfileInfo info;
};
// inspect() plus ownership of the bytes; throws like inspect().
[[nodiscard]] std::shared_ptr<const Profile> load(std::vector<std::uint8_t> bytes);

// A transform endpoint: an ICC profile, or (null) Vecto's working space, extended
// linear sRGB with D65 white (ICC PCS white-point adaptation happens once, here).
struct Endpoint final {
  std::shared_ptr<const Profile> profile;
};

// ICC-004 soft proof. With a printer set, the transform runs source -> printer
// (request intent and BPC) -> printer as input -> destination, so device (e.g.
// CMYK) values never leave the adapter. The printer-to-destination stage is
// relative colorimetric with BPC (paper white and ink black map to destination
// white and black); simulate_ink drops that BPC (ink black is shown); simulate_paper
// uses absolute colorimetric without BPC (paper white and ink black are shown).
struct ProofOptions final {
  std::shared_ptr<const Profile> printer;
  bool simulate_paper{}, simulate_ink{};
};

struct TransformRequest final {
  Endpoint source, destination;
  RenderingIntent intent{RenderingIntent::relative_colorimetric};
  bool black_point_compensation{};
  ProofOptions proof;
  // Digests, intent, flags and kProcessorVersion; never names or paths.
  [[nodiscard]] std::string key() const;
};

// A compiled float transform, safe to apply concurrently from workers.
class Transform final {
 public:
  struct Impl;
  explicit Transform(std::unique_ptr<Impl> impl);
  ~Transform();
  Transform(const Transform&) = delete;
  Transform& operator=(const Transform&) = delete;
  // Pixels are straight RGBA unless premultiplied is set, in which case RGB is
  // unpremultiplied around the transform. Alpha is coverage, never a color channel:
  // it is copied unchanged, and zero-alpha RGB becomes zero. Rejects nonfinite input.
  // RGB-to-RGB routes only.
  void apply(std::span<Pixel> pixels, bool premultiplied = false) const;
  // ICC-005 CMYK routes only: a CMYK source or destination profile, the other
  // endpoint RGB (working or ICC), never a proof. Ink amounts are 4 floats per pixel
  // in [0,1] (0 = no ink); input ink is clamped to [0,1] and output ink clipped there.
  // RGB is straight; alpha is neither read nor written. Rejects nonfinite input.
  void cmyk_to_rgb(std::span<const float> cmyk, std::span<Pixel> straight) const;
  void rgb_to_cmyk(std::span<const Pixel> straight, std::span<float> cmyk) const;
  // Proof transforms only: LittleCMS's gamut check of straight source colors against
  // the printer at the request intent (1 = out of gamut). The check samples source
  // colors re-encoded as gamma-2.2 BT.2020, so wide-gamut colors inside BT.2020 are
  // classified; colors beyond it are classified by their BT.2020 clip.
  void gamut_check(std::span<const Pixel> straight, std::span<std::uint8_t> out_of_gamut) const;
  [[nodiscard]] bool proof() const noexcept;
  [[nodiscard]] const std::string& key() const noexcept;

 private:
  std::unique_ptr<Impl> impl_;
};

// Throws std::runtime_error when either endpoint is not qualified for its direction,
// a proof printer is not a proof target, or a CMYK endpoint meets a proof or CMYK.
[[nodiscard]] std::shared_ptr<const Transform> compile(const TransformRequest& request);

// Bounded, thread-safe LRU of compiled transforms keyed by TransformRequest::key().
// Misses compile on the calling (worker) thread, outside the lock.
class TransformCache final {
 public:
  explicit TransformCache(std::size_t capacity = 16);
  ~TransformCache();
  TransformCache(const TransformCache&) = delete;
  TransformCache& operator=(const TransformCache&) = delete;
  [[nodiscard]] std::shared_ptr<const Transform> get(const TransformRequest& request);
  struct Stats final { std::size_t entries{}, capacity{}, hits{}, misses{}; };
  [[nodiscard]] Stats stats() const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};
// Process-wide cache shared by image decode and output encoding workers.
[[nodiscard]] TransformCache& shared_transform_cache();

}  // namespace vecto::color::icc
