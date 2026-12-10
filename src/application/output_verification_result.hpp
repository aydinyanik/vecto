#pragma once
// Platform-neutral verifier child result handling shared by the native adapters.
#include "vecto/core/output_intent.hpp"
#include "vecto/image_io/image_io.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace vecto::application::detail {

// Reports the verifier's own error text when it exits unsuccessfully.
[[noreturn]] inline void throw_output_verifier_failure(const std::filesystem::path& preview) {
  auto error_path = preview;
  error_path += ".error";
  std::ifstream error(error_path, std::ios::binary);
  std::array<char, 4096> text{};
  error.read(text.data(), text.size());
  throw std::runtime_error("Encoded output verification failed: " +
      (error.gcount() > 0 ? std::string(text.data(), std::size_t(error.gcount())) :
                          "verifier exited without a result"));
}

// Verifier format argument: png/jpg/tiff carry a ":<profile>" suffix for non-sRGB
// delivery; a custom ICC destination is ":icc-<sha256>" (its required embedded identity).
[[nodiscard]] inline std::string output_verifier_mode(const core::RasterExportPreset& preset,
                                                      const core::OutputColorProfile& profile) {
  if (preset.format == core::OutputFormat::exr) return preset.exr_full_float ? "exr-float" : "exr-half";
  // ICC-005 CMYK TIFF: "tiff-cmyk8"/"tiff-cmyk16", always with its ICC identity.
  std::string mode = preset.format == core::OutputFormat::png ?
      (preset.bit_depth == 16 ? "png16" : "png") :
      preset.format == core::OutputFormat::tiff ?
          (profile.cmyk() ? (preset.bit_depth == 16 ? "tiff-cmyk16" : "tiff-cmyk8") : "tiff") : "jpg";
  if (profile.custom()) (mode += ":icc-") += profile.icc->sha256;
  else if (!profile.srgb()) (mode += ':') += core::color_profile_name(profile.built_in);
  return mode;
}

// Parses and validates the bounded inspection preview written by the verifier.
[[nodiscard]] inline image_io::DecodedImage read_output_verifier_result(
    const std::filesystem::path& preview, std::uint32_t width, std::uint32_t height,
    const core::RasterExportPreset& preset, const core::OutputColorProfile& profile) {
  std::ifstream input(preview, std::ios::binary);
  std::array<std::uint32_t, 6> header{};
  input.read(reinterpret_cast<char*>(header.data()), sizeof(header));
  if (!input || header[0] != 0x31564f56 || header[1] != 1 || !header[2] || !header[3] ||
      header[2] > 512 || header[3] > 320 || header[4] != width || header[5] != height)
    throw std::runtime_error("Output verifier returned an invalid inspection header");
  const auto count = std::size_t(header[2]) * header[3];
  if (std::filesystem::file_size(preview) != sizeof(header) + count * sizeof(color::Pixel))
    throw std::runtime_error("Output verifier returned incomplete inspection pixels");
  image_io::DecodedImage result;
  result.metadata.width = header[2]; result.metadata.height = header[3];
  result.metadata.source_width = width; result.metadata.source_height = height;
  result.metadata.channels = preset.format == core::OutputFormat::jpeg ? 3 : 4;
  result.metadata.interpretation = preset.format == core::OutputFormat::exr ?
      image_io::Interpretation::assigned_linear_srgb :
      profile.cmyk() ? image_io::Interpretation::tagged_cmyk :
      profile.custom() ? image_io::Interpretation::tagged_icc :
      profile == core::ColorProfile::adobe_rgb ? image_io::Interpretation::tagged_adobe_rgb :
      profile == core::ColorProfile::display_p3 ? image_io::Interpretation::tagged_display_p3 :
      image_io::Interpretation::tagged_srgb;
  result.pixels.resize(count);
  input.read(reinterpret_cast<char*>(result.pixels.data()), std::streamsize(count * sizeof(color::Pixel)));
  if (!input) throw std::runtime_error("Could not read output inspection pixels");
  for (const auto& pixel : result.pixels) {
    for (auto value : pixel)
      if (!std::isfinite(value)) throw std::runtime_error("Output inspection contains nonfinite pixels");
    if (pixel[3] < 0 || pixel[3] > 1) throw std::runtime_error("Output inspection contains invalid alpha");
  }
  return result;
}

}  // namespace vecto::application::detail
