#pragma once
#include "vecto/core/render_settings.hpp"
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::cli {
enum class Command { help, inspect, render, export_character };
struct Options final {
  Command command{Command::help};
  std::filesystem::path document;
  // export-character (GAME-043): Game Characters by exact Group name or ID, or every one.
  std::vector<std::string> characters;
  bool all_characters{}, overwrite{};
  // D12: the bridge export's options. Report rows left out (row ID, object ID or name), which
  // character files are written, and a check run that writes nothing.
  std::vector<std::string> exclude;
  bool character_json{true}, character_binary{true}, check{};
  std::vector<std::string> artboards, settings;
  bool all_artboards{}, all_settings{}, batch{}, dry_run{}, json{}, progress_jsonl{};
  std::optional<std::int32_t> frame, start, end, step;
  bool timeline{};
  std::optional<std::filesystem::path> output_directory, report;
  std::optional<std::string> filename;
  std::optional<core::OutputFormat> format;
  std::optional<core::OutputSizing> sizing;
  double scale{1};
  std::uint32_t pixels{1};
  std::optional<core::RenderCollision> collision;
  std::optional<std::uint32_t> bit_depth, jpeg_quality, png_compression;
  std::optional<core::ExrCompression> exr_compression;
  std::optional<bool> exr_full_float;
  std::optional<double> exr_dwa_quality, svg_raster_scale;
  // Pixel-art output (OUTPUT-005): raster formats only.
  std::optional<core::PixelSnap> pixel_snap;
  std::optional<bool> antialiasing;
  std::optional<std::uint32_t> upscale;
  // PNG sprite sheets (OUTPUT-006).
  std::optional<bool> sprite_sheet;
  std::optional<std::uint32_t> sprite_columns, sprite_padding;
  std::optional<std::string> video_container, video_encoder, video_codec;
  std::optional<std::uint32_t> video_bitrate, av1_quality, av1_speed, video_bit_depth;
  std::optional<core::Av1RateControl> av1_rate_control;
  // Material channels (procedural-materials.md 11): empty chooses all.
  std::optional<std::vector<std::string>> channels;
};
// Arguments exclude argv[0]. Parsing never initializes Qt, opens a document or writes files.
[[nodiscard]] Options parse_options(std::span<const std::string_view>);
[[nodiscard]] std::string_view help_text() noexcept;
[[nodiscard]] std::filesystem::path utf8_path(std::string_view);
[[nodiscard]] std::string path_utf8(const std::filesystem::path&);
}
