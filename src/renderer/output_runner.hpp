#pragma once

#include "vecto/application/output_batch.hpp"
#include "../application/pdf_output_job.hpp"
#include <array>
#include <functional>
#include <optional>
#include <stop_token>

namespace vecto::renderer {
class OutputRenderer;

enum class OutputRunState { completed, cancelled, failed };
enum class OutputPhase { evaluating = 1, rendering = 2, encoding = 3, publishing = 4,
                         verifying = 5, tracing = 6 };
struct OutputRunProgress final {
  OutputPhase phase{OutputPhase::evaluating};
  unsigned completed{}, total{};
  std::uint64_t rows_complete{}, rows_total{};
  unsigned traced_samples{}, traced_target{};
};
struct OutputRunOptions final {
  bool preview_only{};
  bool collect_preview{true};
};
struct OutputRunCallbacks final {
  // Synchronous on the caller's output thread; callbacks must not throw. The caller
  // owns their captures and must keep them alive until run_output_batch returns.
  std::function<void(const OutputRunProgress&)> progress;
  std::function<void(application::OutputJobSummary)> summary;
  // Optional resident Final playback-cache lookup. Delivery never requires a cache.
  std::function<std::shared_ptr<const core::PlaybackPixels>(
      const application::OutputSnapshot&, std::int64_t)> cached_frame;
};
struct OutputPreviewPixels final {
  std::uint32_t width{}, height{};
  std::vector<std::array<float, 4>> rgba; // Premultiplied working linear-sRGB, bounded to 512 x 320.
};
struct OutputFrameResult final {
  core::OutputFormat format{};
  std::uint64_t source_revision{};
  std::int64_t frame{};
  application::OutputSize size;
  std::filesystem::path destination;
  double render_ms{}, readback_ms{}, encode_ms{}, verify_ms{};
  struct SvgStats final { std::size_t vector_paths{}, embedded_images{}, rasterized_fills{}, rasterized_scopes{}; };
  std::optional<SvgStats> svg;
  std::optional<application::PdfJobResult> pdf;
  std::string trace_summary;
  bool svg_3d_cards{};
};
struct OutputRunResult final {
  OutputRunState state{OutputRunState::failed};
  std::string diagnostic;
  std::filesystem::path failed_destination;
  std::vector<std::string> report_errors;
  std::optional<OutputFrameResult> last_frame;
  std::optional<OutputPreviewPixels> preview;
  std::optional<application::OutputJobSummary> summary;
  bool file_published{}, preflight_failed{};
};

// Full production output execution. The caller exclusively owns the batch while
// this runs, and constructs/uses/destroys renderer on this same output thread.
// Immutable captures survive failures for desktop Retry; work copies are temporary.
[[nodiscard]] OutputRunResult run_output_batch(application::OutputBatch&, OutputRenderer&,
    std::stop_token, const OutputRunOptions& = {}, const OutputRunCallbacks& = {});
} // namespace vecto::renderer
