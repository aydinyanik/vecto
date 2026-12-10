#pragma once
#include "vecto/image_io/image_io.hpp"
#include <filesystem>
#include <functional>

namespace vecto::image_io {
// RGB TIFF is always 16-bit RGBA; CMYK TIFF (ICC-005) is 8 or 16-bit CMYK.
enum class FileOutputFormat { png, jpeg, exr, tiff };
struct FileOutputOptions final {
  FileOutputFormat format{FileOutputFormat::png};
  int jpeg_quality{95};
  int png_compression_level{6};
  int bit_depth{8}; // 8 or 16 bits per channel: PNG, and CMYK TIFF.
  // ICC-005 CMYK TIFF route (see encode_cmyk_tiff). Must equal profile.cmyk() when
  // encoding; the verifier sets it from its mode because it receives only a digest.
  bool cmyk{};
  bool full_float{};
  ExrCompression exr_compression{ExrCompression::zip};
  float exr_dwa_compression_level{45};
  std::optional<color::Pixel> background; // Opaque, straight linear-sRGB JPEG matte.
  double resolution_ppi{96.0};
  // PNG/JPEG/TIFF destination profile; non-sRGB (and every TIFF) embeds a generated
  // ICC profile, a custom destination its own bytes. EXR ignores it. The verifier
  // may pass a custom resource with only its sha256: the embedded identity it requires.
  core::OutputColorProfile profile{core::ColorProfile::srgb};
  std::string description{}; // ImageDescription text (render provenance); empty: none.
  // Data channel files (procedural-materials.md 11): PNG/JPEG/TIFF store the straight values
  // as they are, with no color transform (an sRGB profile, still declared); EXR is unchanged.
  bool values{};
};
using OutputRowConsumer = std::function<void(std::uint32_t first_row, std::span<const color::Pixel>)>;
using OutputRowProducer = std::function<void(const OutputRowConsumer&)>;
// Worker-only. Caller owns a private staging path and atomic publication. Producer
// supplies consecutive, complete scanlines; storage is borrowed only for the call.
// Returns codec time only, excluding time spent producing/readback of pixels.
[[nodiscard]] double encode_output_file(const std::filesystem::path&, std::uint32_t width,
    std::uint32_t height, FileOutputOptions, const OutputRowProducer&, std::stop_token = {});
} // namespace vecto::image_io
