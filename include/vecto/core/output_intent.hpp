#pragma once
#include "color.hpp"
#include "av1_settings.hpp"
#include "ffmpeg_settings.hpp"
#include "pdf_output_settings.hpp"
#include <cmath>
#include <cstdint>
#include <string_view>

namespace vecto::core {
// One shared OUTPUT preset: authored only on explicit Apply.
enum class OutputBackground { artboard, transparent, custom };
enum class OutputFormat { png, jpeg, exr, svg, av1, tiff, ffmpeg, pdf };
[[nodiscard]] inline bool video_output_format(OutputFormat value) noexcept {
  return value==OutputFormat::av1 || value==OutputFormat::ffmpeg;
}
enum class ExrCompression { none, rle, zip, zips, piz, pxr24, b44, b44a, dwaa, dwab };
enum class OutputSizing { scale, exact_width, exact_height };
// Pixel-art output (OUTPUT-005): render-time snap units on the output pixel grid.
enum class PixelSnap : std::uint8_t { off, groups, objects };
inline constexpr std::uint32_t kMaximumOutputUpscale = 16;
// Sprite sheets (OUTPUT-006): a PNG frame range packed into one image plus JSON.
inline constexpr std::uint32_t kMaximumSpriteColumns = 1024;
inline constexpr std::uint32_t kMaximumSpritePadding = 64;
// SVG and PDF stay vector; pixel-art fields apply only to raster delivery.
[[nodiscard]] inline bool raster_pixel_output(OutputFormat value) noexcept {
  return value != OutputFormat::svg && value != OutputFormat::pdf;
}
[[nodiscard]] inline std::string_view pixel_snap_name(PixelSnap value) noexcept {
  switch (value) {
    case PixelSnap::off: return "off";
    case PixelSnap::groups: return "groups";
    case PixelSnap::objects: return "objects";
  }
  return "invalid";
}
struct RasterExportPreset final {
  double scale{1.0};
  // Legacy source compatibility only; canonical presets have no background override.
  OutputBackground background{OutputBackground::artboard};
  OutputSizing sizing{OutputSizing::scale};
  std::uint32_t exact_pixels{1};
  OutputFormat format{OutputFormat::png};
  Color custom_background{255,255,255,255};
  std::uint32_t jpeg_quality{95};
  std::uint32_t png_compression_level{6};
  std::uint32_t bit_depth{8}; // 8 or 16 bits per channel.
  bool exr_full_float{};
  ExrCompression exr_compression{ExrCompression::zip};
  double exr_dwa_compression_level{45};
  double svg_raster_scale{1}; // Unsupported SVG scopes only; relative to output size.
  // Raster formats only; render-time adjustments that never change authored geometry.
  PixelSnap pixel_snap{PixelSnap::off};
  bool antialiasing{true};
  std::uint32_t upscale{1}; // Whole-pixel nearest enlargement of the finished frame.
  // PNG only: a frame range renders as one sprite sheet plus JSON frame data.
  bool sprite_sheet{};
  std::uint32_t sprite_columns{0};  // 0 chooses a near-square grid.
  std::uint32_t sprite_padding{0};  // Transparent pixels around and between frames.
  Av1Settings av1;
  FfmpegSettings ffmpeg;
  PdfSettings pdf;
  friend bool operator==(const RasterExportPreset&, const RasterExportPreset&) = default;
};
[[nodiscard]] inline bool sprite_sheet_output(const RasterExportPreset& value) noexcept {
  return value.sprite_sheet && value.format == OutputFormat::png;
}
// A frame range delivered as one file (video, or a PNG sprite sheet) rather than one per frame.
[[nodiscard]] inline bool single_file_sequence(const RasterExportPreset& value) noexcept {
  return video_output_format(value.format) || sprite_sheet_output(value);
}
// Only the selected sizing input is authority. Derived readouts never become intent.
[[nodiscard]] inline RasterExportPreset canonical_output_preset(RasterExportPreset value) noexcept {
  value.background = OutputBackground::artboard;
  value.custom_background = Color{255,255,255,255};
  if (value.sizing == OutputSizing::scale) value.exact_pixels = 1;
  else value.scale = 1;
  return value;
}
[[nodiscard]] inline bool valid_output_preset(const RasterExportPreset& value) noexcept {
  return (value.background == OutputBackground::artboard || value.background == OutputBackground::transparent || value.background == OutputBackground::custom) &&
      (value.format == OutputFormat::png || value.format == OutputFormat::jpeg || value.format == OutputFormat::exr || value.format == OutputFormat::svg || video_output_format(value.format) || value.format == OutputFormat::tiff ||
       value.format == OutputFormat::pdf) && valid_pdf_settings(value.pdf) &&
      valid_av1_settings(value.av1) && valid_ffmpeg_settings(value.ffmpeg) &&
      (value.exr_compression == ExrCompression::none || value.exr_compression == ExrCompression::rle ||
       value.exr_compression == ExrCompression::zip || value.exr_compression == ExrCompression::zips ||
       value.exr_compression == ExrCompression::piz || value.exr_compression == ExrCompression::pxr24 ||
       value.exr_compression == ExrCompression::b44 || value.exr_compression == ExrCompression::b44a ||
       value.exr_compression == ExrCompression::dwaa || value.exr_compression == ExrCompression::dwab) &&
      valid_color(value.custom_background) && value.jpeg_quality >= 1 && value.jpeg_quality <= 100 &&
      value.png_compression_level <= 9 && (value.bit_depth == 8 || value.bit_depth == 16) &&
      std::isfinite(value.exr_dwa_compression_level) &&
      value.exr_dwa_compression_level >= 1 && value.exr_dwa_compression_level <= 500 &&
      std::isfinite(value.svg_raster_scale) && value.svg_raster_scale >= .25 && value.svg_raster_scale <= 8 &&
      (value.pixel_snap == PixelSnap::off || value.pixel_snap == PixelSnap::groups ||
       value.pixel_snap == PixelSnap::objects) &&
      value.upscale >= 1 && value.upscale <= kMaximumOutputUpscale &&
      value.sprite_columns <= kMaximumSpriteColumns && value.sprite_padding <= kMaximumSpritePadding &&
      (value.sizing == OutputSizing::scale || value.sizing == OutputSizing::exact_width || value.sizing == OutputSizing::exact_height) &&
      std::isfinite(value.scale) && value.scale >= .01 && value.scale <= 8 &&
      value.exact_pixels >= 1 && value.exact_pixels <= 16384 &&
      value.background == OutputBackground::artboard &&
      value.custom_background == Color{255,255,255,255} &&
      (value.sizing == OutputSizing::scale ? value.exact_pixels == 1 : value.scale == 1);
}
[[nodiscard]] inline std::string_view exr_compression_name(ExrCompression value) noexcept {
  switch (value) {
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
[[nodiscard]] inline std::string_view output_format_name(OutputFormat value) noexcept {
  switch (value) {
    case OutputFormat::png: return "png";
    case OutputFormat::jpeg: return "jpeg";
    case OutputFormat::exr: return "exr";
    case OutputFormat::svg: return "svg";
    case OutputFormat::av1: return "av1";
    case OutputFormat::tiff: return "tiff";
    case OutputFormat::ffmpeg: return "ffmpeg";
    case OutputFormat::pdf: return "pdf";
  }
  return "invalid";
}
[[nodiscard]] inline std::string_view output_extension(const RasterExportPreset& value) noexcept {
  if(value.format==OutputFormat::ffmpeg) return ffmpeg_extension(value.ffmpeg);
  if(value.format==OutputFormat::av1) return value.av1.container==Av1Container::mp4 ? "mp4" : "webm";
  return output_format_name(value.format);
}
[[nodiscard]] inline std::string_view output_background_name(OutputBackground value) noexcept {
  switch (value) {
    case OutputBackground::artboard: return "artboard";
    case OutputBackground::transparent: return "transparent";
    case OutputBackground::custom: return "custom";
  }
  return "invalid";
}
[[nodiscard]] inline std::string_view output_sizing_name(OutputSizing value) noexcept {
  switch (value) {
    case OutputSizing::scale: return "scale";
    case OutputSizing::exact_width: return "exact-width";
    case OutputSizing::exact_height: return "exact-height";
  }
  return "invalid";
}
} // namespace vecto::core
