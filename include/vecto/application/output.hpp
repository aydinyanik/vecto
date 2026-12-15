#pragma once

#include "vecto/core/data_table_store.hpp"
#include "vecto/core/document_view_settings.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/playback_cache.hpp"
#include <filesystem>
#include <memory>
#include <span>
#include <stop_token>
#include <unordered_map>

namespace vecto::core { class ResourceBudget; }
namespace vecto::application {
class OutputMemory;

// Requests and saved document settings use the same framework-free intent.
using core::OutputBackground;
using core::OutputFormat;
using core::OutputSizing;
using core::RasterExportPreset;
struct OutputSize final {
  std::uint32_t width{}, height{};
  std::size_t staging_bytes{}; // Peak Final readback strip, not a full F32 frame.
  double scale{1.0}; // Resolved uniform document-to-pixel mapping for eval AND render.
  // Whole-pixel enlargement already included in width, height and scale; rendering
  // and pixel snapping use the grid divided by it (OUTPUT-005 Upscale).
  std::uint32_t upscale{1};
};
struct OutputSnapshot final {
  // Declared first so the charge outlives the owned document and pinned resources.
  std::shared_ptr<OutputMemory> memory;
  core::Document document;
  core::Uuid artboard;
  std::uint64_t source_revision{};
  std::int64_t frame{};
  RasterExportPreset preset;
  OutputSize size;
  std::unordered_map<std::string, std::shared_ptr<const core::ImagePixels>> images;
  std::unordered_map<std::string, core::TextFontResources> fonts;
  // Data Source tables and the images their cells name, as the canvas showed them at capture.
  std::shared_ptr<const core::DataTableSnapshot> data_tables;
  core::Uuid render_setting;
  std::string render_setting_name;
  core::Layer3DSupportReport layer_3d_support;
  // Explicit opt-in by a qualified adapter; never serialized into document intent.
  bool simulation_replay{};
  // Output-resolution playback cache frames rendered by this same pipeline for the
  // captured revision (empty: render every frame). Never serialized.
  std::optional<core::PlaybackFrameKey> playback_frames;
  std::string playback_view;
  // The canvas transparency background at capture: video's matte for a transparent artboard.
  core::TransparencyBackground transparency_background{core::TransparencyBackground::checkerboard_dark};
  // FX Baker frames valid for the captured document (docs/features/fx-baker.md):
  // evaluation reuses only these; any other frame renders live. Never serialized.
  std::shared_ptr<const core::FxBakeFingerprintTable> fx_bakes;
  bool fx_bake_compact{};  // a reused frame is Compact (lossy DWAA)
  // View previews (the 3D Preview panel's channels, procedural-materials.md 10): objects
  // drawn with another graph output or the Viewer in place of Main. Delivery leaves it empty,
  // except a channel render (set_output_channel).
  core::GraphChannelViews graph_channel_views;
  // A channel render (procedural-materials.md 11): the artboard's Material drawn with this
  // output; `channel_data`: a Data channel, its numbers written with no color transform.
  std::string channel;
  bool channel_data{};
};
// Stored FX Baker frames that match `document` now. `compact`: any of them is Compact.
[[nodiscard]] std::shared_ptr<const core::FxBakeFingerprintTable> valid_fx_bakes(const core::Document&,
                                                                              bool* compact = nullptr);
// Identity of an artboard's output-resolution playback cache frames: the board, its
// exact output pixel grid and the pixel-art fields that change those pixels. Content
// revision is carried by the cache key.
[[nodiscard]] std::string playback_output_view(core::Uuid artboard, const OutputSize&, const RasterExportPreset&);
// Enabled rigid bodies, ropes or fluids: raster Output cannot capture the document yet.
[[nodiscard]] bool has_live_physics(const core::Document&);

// PNG/JPEG delivery profile: the captured artboard's output profile, else the
// document editing profile; sRGB for a Data channel file. EXR and video keep their own
// linear/sRGB contracts.
[[nodiscard]] core::OutputColorProfile output_color_profile(const OutputSnapshot&);

// Throws actionable preflight diagnostics; does not mutate the editor.
[[nodiscard]] OutputSize output_size(double width, double height, double scale);
[[nodiscard]] OutputSize resolve_output_size(double width, double height, const RasterExportPreset&);
[[nodiscard]] OutputSize resolve_output_size(const core::ArtboardIntent&, const RasterExportPreset&);
// The Output Size of the Material on `artboard` (procedural-materials.md MAT-013), 0 without one.
[[nodiscard]] std::uint32_t material_output_size(const core::Document&, core::Uuid artboard);
// A Material artboard (`material_output_size` above 0) renders its texture extent at the
// preset's scale in raster formats; any other board, and Exact sizing, as above.
[[nodiscard]] OutputSize resolve_output_size(const core::ArtboardIntent&, const RasterExportPreset&,
                                             std::uint32_t material_output_size);
// `board` of `document`, with its Material's Output Size.
[[nodiscard]] OutputSize resolve_output_size(const core::Document&, const core::ArtboardIntent& board,
                                             const RasterExportPreset&);
[[nodiscard]] OutputSnapshot capture_output(const core::EditorServices&, RasterExportPreset);
[[nodiscard]] OutputSnapshot capture_output(const core::EditorServices&, core::Uuid artboard, RasterExportPreset);
[[nodiscard]] OutputSnapshot capture_output(const core::EditorServices&, core::Uuid artboard, RasterExportPreset,
                                           const core::ResourceBudget&);
[[nodiscard]] OutputSnapshot capture_output(const core::EditorServices&, core::Uuid artboard,
    core::Uuid render_setting, const core::ArtboardRenderValues&);
// View previews (Pixel Preview, Size Preview, OUTPUT-005): the displayed document,
// including an edit in progress. Never used for delivery.
[[nodiscard]] OutputSnapshot capture_output_preview(const core::EditorServices&, core::Uuid artboard,
    core::Uuid render_setting, const core::ArtboardRenderValues&);
// Metadata-only validation for UI summaries; no evaluation, codecs or file access.
void validate_output_preset(const RasterExportPreset&, core::Color artboard_background);
// Video has no alpha channel: a transparent artboard renders over the canvas transparency
// background (Checkerboard Light and White give white, Checkerboard Dark and Black give
// black). Empty when the format keeps transparency or the background is already opaque.
[[nodiscard]] std::string output_background_warning(const RasterExportPreset&, core::Color artboard_background,
                                                    core::TransparencyBackground);
// The opaque color video frames are composited over.
[[nodiscard]] core::Color video_matte(core::Color artboard_background, core::TransparencyBackground) noexcept;
// ICC-005: a CMYK output profile delivers only as CMYK TIFF; PNG and JPEG reject it.
void validate_output_profile(const RasterExportPreset&, const core::OutputColorProfile&);
// Worker-only. Layout normalization affects the private snapshot, not authored state.
// `sampled` (optional) receives the document as sampled for the frame (solids, catchers,
// lights and cameras of the path tracer, docs/features/solids-3d.md "Output").
// Delivery is always Final; only the Interactive playback cache passes another quality.
// Frames of one capture share an OutputEvaluation, so simulations and evaluation caches
// advance like playback instead of restarting for every frame. `source` identifies the
// capture; a different source replaces the retained evaluator.
struct OutputEvaluation final {
  const void* source{};
  std::unique_ptr<core::RectangleEvaluator> evaluator;
};
[[nodiscard]] core::EvaluatedScene evaluate_output(OutputSnapshot&, std::stop_token = {},
    core::AppearanceProbeRenderer = {}, core::Document* sampled = nullptr,
    core::EvaluationQuality = core::EvaluationQuality::final, OutputEvaluation* reuse = nullptr,
    const void* source = nullptr);
// Worker-only, new files only unless `replace` (the Overwrite collision policy).
// Same-filesystem hard-link publication is atomic; unsupported filesystems fail closed.
// A replacing publication atomically renames the finished file over the destination,
// so a failed render leaves the existing file untouched.
void publish_output(const std::filesystem::path&, std::span<const std::uint8_t>,
                    std::stop_token = {}, bool replace = false);

// Worker-owned private directory on the destination filesystem. Codecs may write
// only inside this directory. Destruction removes staging, never user output.
class OutputPublication final {
 public:
  explicit OutputPublication(std::filesystem::path destination, std::uint64_t required_space = 0,
                             bool replace = false);
  ~OutputPublication();
  OutputPublication(const OutputPublication&) = delete;
  OutputPublication& operator=(const OutputPublication&) = delete;
  [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }
  void commit(std::stop_token = {});
 private:
  std::filesystem::path destination_, directory_, file_;
  bool replace_{};
  bool published_{};
};

} // namespace vecto::application
