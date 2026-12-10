#pragma once
// API-017 output settings and delivery planning over explicit artboards (docs/slices/API-017-output.md):
// a describe of render settings, render-setting edits through ArtboardCommands::apply_render_settings with
// the Output window's local render-settings history, and the side-effect-free plan of one export (target,
// effective preset, frames, destination and refusals). Rendering and publication stay in the desktop's
// output pipeline; nothing here writes files.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/render_settings.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
struct ArtboardIntent;
inline constexpr std::size_t kOutputArtboards = 32, kOutputExportFrames = 10000, kOutputExportJobs = 8;
inline constexpr std::uint32_t kOutputExportMaxEdge = 8192;

struct OutputDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<const ArtboardIntent*> artboards;  // valid until the next document edit
  std::size_t history_undo{}, history_redo{};    // the render-settings history depth
  AutomationState state;
};

// Output values patched onto a render setting (edits) or a capture (export overrides).
struct OutputPresetPatch final {
  std::optional<OutputFormat> format;
  std::optional<double> scale, svg_raster_scale;
  std::optional<OutputSizing> sizing;
  std::optional<std::uint32_t> exact_pixels, jpeg_quality, png_compression_level, bit_depth;
  std::optional<bool> exr_full_float;
  std::optional<ExrCompression> exr_compression;
  std::optional<Av1Container> container;
  // Pixel-art output (OUTPUT-005); raster formats only.
  std::optional<PixelSnap> pixel_snap;
  std::optional<bool> antialiasing;
  std::optional<std::uint32_t> upscale;
  // PNG sprite sheets (OUTPUT-006).
  std::optional<bool> sprite_sheet;
  std::optional<std::uint32_t> sprite_columns, sprite_padding;
  [[nodiscard]] bool empty() const noexcept;
  [[nodiscard]] bool sets_sprite_sheet() const noexcept { return sprite_sheet || sprite_columns || sprite_padding; }
  [[nodiscard]] bool sets_pixel_art() const noexcept { return pixel_snap || antialiasing || upscale; }
  void apply(RasterExportPreset&) const;
};
struct OutputRequestPatch final {
  std::optional<RenderFrameMode> frames;
  std::optional<std::int64_t> start, end, step;
  std::optional<RenderCollision> collision;
  std::optional<std::string> filename;
  std::optional<std::vector<std::string>> channels;  // Material channels (empty: All)
  void apply(RenderRequestSettings&) const;
};

// overwrite_confirmation: the project's "don't ask again" answer to the image-sequence
// overwrite confirmation (document undo, not render-settings history).
enum class OutputEditKind { set, undo, redo, overwrite_confirmation };
struct OutputEditRequest final {
  OutputEditKind kind{OutputEditKind::set};
  bool overwrite_without_asking{};  // overwrite_confirmation only
  std::vector<std::string> artboards;
  std::optional<std::string> setting;  // a render setting ID on every artboard, else each active one
  // A named preset's values, applied before the explicit fields (resolved by the caller).
  std::optional<RasterExportPreset> preset;
  std::optional<OutputRequestPatch> preset_request;
  OutputPresetPatch output;
  OutputRequestPatch request;
};
struct OutputEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> changed;
  bool committed{}, history_recorded{};
  std::string message;
  AutomationState state;
};

// game_character (GAME-004): a defined character's .vchar.json and atlas PNG; not an artboard export.
enum class OutputExportKind { still, sequence, video, lottie, game_character };
struct OutputExportRequest final {
  OutputExportKind kind{OutputExportKind::still};
  std::string artboard;
  std::optional<std::string> setting;
  std::filesystem::path path;  // still/video/lottie: the file; sequence: the numbered-file prefix
  std::optional<std::int32_t> frame, start, end;
  std::int32_t step{1};
  OutputPresetPatch output;  // capture-only overrides, never authored
  bool overwrite{};
  // Material channels to write, one file each (procedural-materials.md 11; empty: All);
  // none: the render setting's.
  std::optional<std::vector<std::string>> channels;
};
struct OutputExportPlan final {
  std::optional<LifecycleRefusal> refusal;
  Uuid artboard, setting;
  ArtboardRenderValues values;  // the render setting's values with the overrides applied
  std::int32_t frame{}, start{}, end{}, step{1};
  std::filesystem::path destination;  // still/video/lottie file, or the sequence prefix
  bool replace{};                     // destination exists and overwrite was requested
  AutomationState state;
};
// Absolute, normalized, bounded destination in an existing folder; an existing regular file needs
// `overwrite` (`replace` reports it), anything else that exists is refused.
[[nodiscard]] std::optional<LifecycleRefusal> validate_output_destination(const std::filesystem::path&, bool overwrite,
                                                                          bool* replace = nullptr);
}  // namespace vecto::core
