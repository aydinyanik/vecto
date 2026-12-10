#pragma once
#include "vecto/application/output.hpp"
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string_view>

namespace vecto::application {
struct LottieReuse;
inline constexpr std::string_view lottie_player_version = "5.13.0";
enum class LottieStatus { native, vector_conversion, raster_fallback, blocked, not_in_output };
enum class LottiePhase { scanning, converting, measuring };
enum class LottieQuality { high, balanced };
struct LottieTolerances final {
  double scalar_relative, color_channel, color_oklab;
  double temporal_color_channel, temporal_color_oklab;
  double mapping_coordinate, mapping_pixels;
  double geometry_pixels;
};
[[nodiscard]] std::string_view lottie_quality_name(LottieQuality) noexcept;
[[nodiscard]] LottieTolerances lottie_tolerances(LottieQuality) noexcept;
// Output FPS choices offered for export/preview; 0 keeps the artboard's own rate.
inline constexpr std::array<double, 6> lottie_output_fps_choices{0, 24, 25, 30, 50, 60};
struct LottieBytes final {
  std::size_t geometry{}, transforms{}, styles{}, metadata{}, assets{};
  [[nodiscard]] std::size_t total() const noexcept {
    return geometry + transforms + styles + metadata + assets;
  }
};
struct LottieRow final {
  std::string id, parent, name, reason;
  core::Uuid source;
  std::optional<core::Uuid> tag;
  LottieStatus status{LottieStatus::not_in_output};
  // Left out of the output by the recipe (the row or an ancestor); still read by consumers.
  bool excluded{};
  // Its conversion work came unchanged from the previous analysis (selective reconversion).
  bool reused{};
  LottieBytes bytes;
  std::size_t paths{}, stored_keys{}, gradient_stops{};
  std::size_t vertices{}, vertex_keys{}, unreduced_shape_keys{}, unreduced_geometry_bytes{};
};
// Output configuration, not authored state: image assets are either embedded as
// data URIs (self-contained JSON) or published as content-named sidecar PNG files.
enum class LottieAssetDelivery { embedded, sidecar };
[[nodiscard]] std::string_view lottie_asset_delivery_name(LottieAssetDelivery) noexcept;
// One encoded image asset (sRGB PNG). `path` is relative to the JSON file ("images/<name>.png").
struct LottieAsset final {
  std::string id, path;
  std::vector<std::uint8_t> png;
  std::uint32_t width{}, height{};
  std::size_t references{};
  bool rasterized{}, flattened{};
};
// Premultiplied linear-sRGB pixels of an isolated Final scene region, from the
// application's production renderer on the calling (analysis worker) thread.
struct LottieRaster final {
  std::uint32_t width{}, height{};
  std::vector<std::array<float,4>> rgba;
  double render_ms{}, readback_ms{};
  std::size_t gpu_cache_bytes{};
};
using LottieRasterizer=std::function<LottieRaster(const core::EvaluatedScene&, core::Rect region,
    double scale, std::stop_token)>;
// Disposable output data. No source document, evaluator or external asset handles
// survive conversion. The identical minified bytes feed preview and publication.
struct LottieCandidate final {
  core::Uuid artboard;
  core::Uuid root;
  // Composition pixels = (artboard-local position - origin) * scale.
  core::Point origin;
  std::string name, json, diagnostic;
  std::uint64_t source_revision{};
  std::uint32_t width{}, height{};
  // Output composition rate; source keys keep their time in seconds.
  double scale{1}, fps{30}, source_fps{30};
  std::int32_t source_start{}, source_end{};
  // output_frame = (source_frame - source_start) * fps / source_fps.
  [[nodiscard]] double output_frame(double source_frame) const noexcept {
    const double time = source_frame - source_start;
    return fps == source_fps ? time : time * (fps / source_fps);
  }
  [[nodiscard]] double duration_seconds() const noexcept {
    return (double(source_end) - source_start + 1) / source_fps;
  }
  [[nodiscard]] double output_frames() const noexcept { return duration_seconds() * fps; }
  LottieQuality quality{LottieQuality::high};
  std::vector<LottieRow> rows;
  std::size_t evaluated_samples{}, scalar_samples{}, color_samples{};
  std::size_t geometry_samples{};
  // Cloner/Packing occurrences from whole-range samples. Unshared and shared
  // bytes measure both forms of the same instance output at the same tolerance.
  std::size_t instance_occurrences{}, instance_assets{}, instance_references{}, instance_samples{};
  std::size_t instance_unshared_bytes{}, instance_shared_bytes{};
  double instance_probe_error{};
  // Explicit topology/discontinuity events (source frames, fractional), the
  // time-bounded layers they add and the evaluations spent locating them.
  std::vector<double> topology_events;
  std::size_t topology_layers{}, topology_samples{};
  // LOTTIE-007 appearance delivery. Sidecar asset bytes are outside `json`.
  LottieAssetDelivery delivery{LottieAssetDelivery::embedded};
  std::vector<LottieAsset> assets;
  std::size_t outlined_strokes{}, outline_vertices{}, image_layers{}, rasterized_scopes{};
  std::size_t raster_pixels{}, raster_gpu_cache_bytes{};
  double raster_ms{}, readback_ms{}, encode_ms{};
  [[nodiscard]] std::size_t sidecar_bytes() const noexcept;
  // Lottie is sRGB-only; color samples outside sRGB are clipped and counted here.
  std::size_t gamut_clipped_samples{};
  double evaluation_ms{}, conversion_ms{}, curve_probe_error{};
  double color_probe_error{}, color_channel_probe_error{};
  double mapping_coordinate_probe_error{}, mapping_pixel_probe_error{};
  double geometry_spatial_probe_error{}, geometry_temporal_probe_error{};
  // Branch-scoped selective reconversion: top-level artboard branches, those no source
  // change reached since the previous analysis, the fitted results taken from it, and
  // why nothing could be reused when one was offered. `reuse` is this analysis' work
  // for the next one (immutable; memory reported by lottie_reuse_bytes).
  std::size_t branches{}, unchanged_branches{}, reused_results{};
  std::string reuse_note;
  std::shared_ptr<const LottieReuse> reuse;
  [[nodiscard]] bool exportable() const noexcept;
  [[nodiscard]] std::string report() const;
};
[[nodiscard]] std::string_view lottie_status_name(LottieStatus) noexcept;
// Worker-only Final evaluation of one already frozen output capture.
[[nodiscard]] LottieCandidate analyze_lottie(OutputSnapshot snapshot,
    LottieQuality quality = LottieQuality::high, std::stop_token stop = {}, std::function<void(LottiePhase)> progress = {});
// fps is the output composition rate; 0 keeps the artboard's playback FPS.
// An empty rasterizer blocks contributions that need a chosen raster conversion.
struct LottieSnapshot final {
  OutputSnapshot output; core::Uuid root; double fps{};
  LottieAssetDelivery delivery{LottieAssetDelivery::embedded};
  LottieRasterizer rasterizer;
  core::AppearanceProbeRenderer appearance_probe;
  // Per-row recipe choice: a raster fallback row (source id) rendered at 2× or 4× the
  // output scale. Output configuration only; absent rows use 1×.
  std::map<std::string,int> raster_density;
  // Per-row recipe choice: rows (source ids) whose own contribution, with their
  // descendants, is left out of the output. They still feed every generator, mask
  // or reference that consumes them.
  std::set<std::string> excluded;
  // The work of an earlier analysis of this artboard (LottieCandidate::reuse).
  std::shared_ptr<const LottieReuse> previous;
};
[[nodiscard]] std::size_t lottie_reuse_bytes(const LottieReuse&) noexcept;
// UI-thread immutable capture; an object retains its ancestors and source dependencies.
[[nodiscard]] LottieSnapshot capture_lottie(const core::EditorServices&, core::Uuid root);
[[nodiscard]] LottieCandidate analyze_lottie(LottieSnapshot snapshot,
    LottieQuality quality = LottieQuality::high, std::stop_token stop = {}, std::function<void(LottiePhase)> progress = {});
// Worker-only. Stages `bytes` and the given sidecar assets beside `json` on the
// destination filesystem. commit() publishes sidecars first and the JSON entry
// point last; an existing different file is never overwritten, an identical
// content-named sidecar is reused, and a failed or cancelled commit removes every
// file and directory it published, so no partial export remains.
class LottiePublication final {
 public:
  LottiePublication(std::filesystem::path json, std::string_view bytes,
      const std::vector<LottieAsset>& sidecars = {}, std::stop_token = {});
  ~LottiePublication();
  LottiePublication(const LottiePublication&) = delete;
  LottiePublication& operator=(const LottiePublication&) = delete;
  void commit(std::stop_token = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::application
