#pragma once

#include "vecto/color/processor.hpp"
#include "vecto/color/rgb_space.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/icc_profile_resource.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core { struct CryptomatteData; }

namespace vecto::image_io {

// Disposable adapter values. The caller retains original compressed source bytes.
enum class InputSpace { automatic, assign_srgb, assign_linear_srgb };
// How the stored alpha channel relates to RGB. automatic follows the file (PNG/PSD
// straight, EXR premultiplied); ignore makes the image opaque and keeps every RGB value.
// Premultiplied RGB with zero alpha is light without coverage and is kept.
enum class InputAlpha { automatic, straight, premultiplied, ignore };
// Tagged values come from a content-identified embedded ICC profile or explicit tag.
// tagged_icc: a custom RGB ICC profile converted through the vecto::color::icc adapter.
// tagged_cmyk: CMYK JPEG/TIFF ink samples converted once through their embedded CMYK profile.
enum class Interpretation { assumed_srgb, tagged_srgb, assigned_srgb, assigned_linear_srgb,
                            tagged_adobe_rgb, tagged_display_p3, tagged_icc, tagged_cmyk, unsupported };

struct Limits final {
  std::size_t source_bytes{core::image_limits::source_bytes};
  std::size_t working_bytes{core::image_limits::working_bytes};
  std::uint32_t dimension{core::image_limits::dimension};
};

struct Metadata final {
  std::uint32_t source_width{}, source_height{}, width{}, height{};
  int orientation{1};
  int channels{};
  int data_x{}, data_y{}, full_x{}, full_y{}, full_width{}, full_height{};
  std::string format;
  std::string reported_space;
  std::vector<std::uint8_t> icc_profile;
  // Set whenever icc_profile is present: content identity and presentation name.
  std::string profile_sha256, profile_description;
  Interpretation interpretation{Interpretation::unsupported};
  std::string warning;
};

// Storage of decoded pixels: float, or IEEE half floats written row by row so a
// full-size float copy never exists.
enum class PixelStorage { float32, half };
struct DecodedImage final {
  Metadata metadata;
  // Oriented pixel centers are (x + 0.5, y + 0.5). Extended linear-sRGB, premultiplied RGBA.
  // Empty for unresolved profiles; source/metadata remain available for reassignment.
  // Exactly one of these is filled, as PixelStorage requests.
  std::vector<color::Pixel> pixels;
  std::vector<std::array<std::uint16_t, 4>> half_pixels;
  // Render passes without alpha (decode_exr_passes, half storage, linear input) fill these
  // instead: 1-3 interleaved half channels per pixel, opaque (see core::CompactImagePixels).
  std::uint8_t compact_channels{};
  std::vector<std::uint16_t> compact_half;
  // A Cryptomatte layer (decode_exr_passes of an ExrPass::cryptomatte pass) fills this
  // instead of pixels: its ranks and manifest.
  std::shared_ptr<const core::CryptomatteData> cryptomatte;
  // Pixels with a NaN or Inf sample in any channel (render-engine defects). Decoding keeps
  // them with every channel stored as NaN, so NaN Cleanup can find and repair them.
  std::uint64_t nonfinite_pixels{};
};

enum class ExrCompression { none, rle, zip, zips, piz, pxr24, b44, b44a, dwaa, dwab };
[[nodiscard]] constexpr std::string_view exr_compression_name(ExrCompression value) noexcept {
  switch(value) {
    case ExrCompression::none: return "none";
    case ExrCompression::rle: return "rle";
    case ExrCompression::zip: return "zip";
    case ExrCompression::zips: return "zips";
    case ExrCompression::piz: return "piz";
    case ExrCompression::pxr24: return "pxr24";
    case ExrCompression::b44: return "b44";
    case ExrCompression::b44a: return "b44a";
    case ExrCompression::dwaa: return "dwaa";
    case ExrCompression::dwab: return "dwab";
  }
  return "invalid";
}
struct PngOutputOptions final {
  int compression_level{6};
  int bit_depth{8}; // 8 or 16 bits per channel.
  core::OutputColorProfile profile{core::ColorProfile::srgb};
  std::string description{}; // ImageDescription text (render provenance); empty: none.
};
struct ExrOutputOptions final {
  bool full_float{};
  ExrCompression compression{ExrCompression::zip};
  float dwa_compression_level{45};
};

// Synchronous worker APIs; never call from paint or pointer-move callbacks.
// Throws on malformed/unsupported input, limits or cancellation. No partial output.
// subimage selects a stored image within the source, such as a PSD layer (psd_layers.hpp).
[[nodiscard]] DecodedImage decode(std::span<const std::uint8_t> original,
    InputSpace input = InputSpace::automatic, Limits limits = {}, std::stop_token stop = {},
    std::string_view filename_hint = "source", PixelStorage storage = PixelStorage::float32,
    std::uint32_t subimage = 0, InputAlpha alpha = InputAlpha::automatic);
// The same, read from the file where it lies: a source over image_limits::resident_source_bytes
// is not loaded (no source byte limit). The caller checks that the file did not change meanwhile.
[[nodiscard]] DecodedImage decode(const std::filesystem::path& path,
    InputSpace input = InputSpace::automatic, Limits limits = {}, std::stop_token stop = {},
    std::string_view filename_hint = "source", PixelStorage storage = PixelStorage::float32,
    std::uint32_t subimage = 0, InputAlpha alpha = InputAlpha::automatic);

// Receives each finished row of decode_rows: the image's metadata (complete before the first
// row), y, then that row's premultiplied working pixels.
using DecodedRow = std::function<void(const Metadata&, std::uint32_t, std::span<const color::Pixel>)>;
// Rows decode_rows reads and columns it converts, each sorted, unique and inside the image;
// empty means all. Rows that are not listed are skipped (and not decompressed where the
// format stores them apart), so a sampling caller pays only for its samples.
struct RowSelection final {
  std::vector<std::uint32_t> rows, columns;
};
// Called once with the metadata, before the first row.
using RowSelector = std::function<RowSelection(const Metadata&)>;
// decode() without the whole-image buffer: each row goes to `row` (top to bottom) instead of
// `pixels`, with the values decode() would store there. With `select`, only the selected rows
// arrive, each holding only the selected columns in order. An image with an EXIF orientation is
// not streamed: it decodes into `pixels` as decode() does, and neither callback is called. The
// pixel limits are decode()'s, so the same sources are accepted and refused.
[[nodiscard]] DecodedImage decode_rows(std::span<const std::uint8_t> original, const DecodedRow& row,
    InputSpace input = InputSpace::automatic, Limits limits = {}, std::stop_token stop = {},
    std::string_view filename_hint = "source", const RowSelector& select = {});
// The same, read from the file where it lies instead of from a copy of its bytes. The caller
// checks that the file did not change meanwhile.
[[nodiscard]] DecodedImage decode_rows(const std::filesystem::path& path, const DecodedRow& row,
    InputSpace input = InputSpace::automatic, Limits limits = {}, std::stop_token stop = {},
    std::string_view filename_hint = "source", const RowSelector& select = {});

// The half pixels decode() yields for an untagged 8-bit PNG of these straight RGBA rows, for a
// caller already holding them. Rows convert in parallel. Without `alpha`, their A is ignored.
[[nodiscard]] DecodedImage decode_untagged_srgb8(std::span<const std::uint8_t> rgba, std::uint32_t width,
    std::uint32_t height, std::size_t stride, bool alpha, Limits limits = {}, std::stop_token stop = {});

// Applies the pinned working-to-sRGB transform once to straight RGB. Alpha is
// coverage, zero-alpha RGB becomes zero. Output is explicitly tagged sRGB RGBA8 PNG,
// or, for another destination profile, converted, clipped and ICC-tagged RGBA8.
// A custom ICC destination converts through the ICC adapter and embeds its bytes.
// This produces bytes only; the application owns atomic file publication.
[[nodiscard]] std::vector<std::uint8_t> encode_png(std::uint32_t width,
    std::uint32_t height, std::span<const color::Pixel> working_premultiplied,
    PngOutputOptions options = {}, Limits limits = {}, std::stop_token stop = {});
// GAME-044: sRGB-tagged RGBA8 PNG of already encoded, straight (unassociated) bytes, stored
// unchanged, including the colour of zero-alpha texels (atlas edge bleed).
[[nodiscard]] std::vector<std::uint8_t> encode_png_rgba8(std::uint32_t width, std::uint32_t height,
    std::span<const std::uint8_t> rgba, std::stop_token stop = {});
enum class SdrFormat { png, jpeg, tiff, targa };
// JPEG requires an explicit opaque linear background when input is translucent.
[[nodiscard]] std::vector<std::uint8_t> encode_sdr(SdrFormat format,
    std::uint32_t width, std::uint32_t height,
    std::span<const color::Pixel> working_premultiplied,
    std::optional<color::Pixel> background = {}, int jpeg_quality = 95,
    core::OutputColorProfile profile = core::ColorProfile::srgb,
    Limits limits = {}, std::stop_token stop = {});

// ICC-005 CMYK TIFF for a CMYK custom destination (OutputColorProfile::cmyk()):
// the RGB composition converts once through the ICC adapter at relative colorimetric
// with black-point compensation. There is no alpha: translucency is composited over
// unprinted paper (working white) first. Uncompressed, contiguous, 8 or 16 bits per
// ink, InkSet CMYK, with the resource's own bytes embedded. PNG, JPEG and Targa
// reject CMYK destinations. No native CMYK, spot or separation data is produced.
[[nodiscard]] std::vector<std::uint8_t> encode_cmyk_tiff(std::uint32_t width,
    std::uint32_t height, std::span<const color::Pixel> working_premultiplied,
    const core::OutputColorProfile& profile, int bit_depth = 16, double resolution_ppi = 96,
    Limits limits = {}, std::stop_token stop = {});

// OpenEXR output preserves negative/above-one linear-sRGB values and writes
// matching chromaticities. Half and float are explicit, with associated alpha.
[[nodiscard]] std::vector<std::uint8_t> encode_exr(std::uint32_t width,
    std::uint32_t height, std::span<const color::Pixel> working_premultiplied,
    ExrOutputOptions options = {}, Limits limits = {}, std::stop_token stop = {});

// Offline radiometric layers: FLOAT/ZIP, already associated, in the declared
// linear basis (chromaticities for Rec.709, ACEScg or Rec.2020). No conversion,
// clipping, alpha multiplication or zero-alpha erasure (additive/signed data can be
// meaningful even with zero coverage). The first layer is beauty RGBA (empty name);
// later names prefix their channels. `channels` names the stored components of each
// pixel in order (R, G, B, A when empty; {"Z"} stores a depth pass from red). Parts
// writes one part per layer; channels writes every layer into one part.
enum class ExrLayerLayout { parts, channels };
struct ExrLayer final {
  std::string name;
  std::span<const color::Pixel> pixels;
  std::vector<std::string> channels{};
};
[[nodiscard]] std::vector<std::uint8_t> encode_exr_layers(std::uint32_t width,
    std::uint32_t height, std::span<const ExrLayer>, color::LinearRgbSpace,
    std::string_view description, Limits limits = {}, std::stop_token stop = {},
    ExrLayerLayout layout = ExrLayerLayout::parts);

// Compact FX Baker frames: premultiplied RGBA half samples (8 bytes per pixel,
// renderer working space) as a single-part OpenEXR with DWAA compression. Color
// channels are lossy at `dwa_level`, alpha is lossless. No conversion or clipping.
// encode: empty on failure. decode: false unless it yields exactly width x height.
[[nodiscard]] std::vector<std::byte> encode_half_exr_dwaa(std::span<const std::byte> half_rgba,
    std::uint32_t width, std::uint32_t height, double dwa_level = 45);
[[nodiscard]] bool decode_half_exr(std::span<const std::byte> encoded, std::uint32_t width,
    std::uint32_t height, std::span<std::byte> half_rgba);

// Actual runtime codecs, not a hardcoded PNG/JPEG allowlist.
[[nodiscard]] std::string codec_inventory();
[[nodiscard]] std::string extension_inventory();
struct FormatCapability final {
  std::string format;
  bool read{}, write{}, memory_read{}, memory_write{};
};
// Read/write capabilities for the CG and game formats shipped in this packet.
[[nodiscard]] std::vector<FormatCapability> format_capabilities();

// Vecto-generated ICC v4 matrix/TRC profile of a built-in editing profile, as
// embedded by PNG/TIFF output (PDF export characterizes RGB paint with it).
[[nodiscard]] std::vector<std::uint8_t> built_in_icc_profile(core::ColorProfile profile);
}  // namespace vecto::image_io
