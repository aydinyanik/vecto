#pragma once
#include "vecto/application/output.hpp"
#include <span>
#include <unordered_set>

namespace vecto::application {
// Same order as core::RenderCollision.
enum class OutputCollision { stop, rename, skip_existing, overwrite };
[[nodiscard]] std::string_view output_collision_name(OutputCollision) noexcept;
struct OutputFileSummary final {
  core::Uuid artboard;
  std::string name, state, diagnostic;
  std::filesystem::path requested, destination;
  OutputSize size;
  RasterExportPreset preset;
  std::uint64_t revision{};
  std::int64_t frame{};
  core::Uuid render_setting;
};
struct OutputJobSummary final {
  core::Uuid job;
  std::string state, diagnostic;
  std::filesystem::path manifest;
  std::vector<OutputFileSummary> files;
  struct Sidecar { std::filesystem::path destination; std::string state, diagnostic; };
  std::vector<Sidecar> sidecars;
};
// One session-owned batch; worker-only mutation while running. Reports are audit
// records, NOT resumable snapshot packages. Completed user files are never cache.
struct OutputFrameRange final {
  std::int32_t start{}, end{}, step{1};
};
struct OutputBatchFile final {
  OutputSnapshot snapshot;
  std::filesystem::path destination;
  bool published{};
  std::string failure;
  bool cancelled{};
  bool skipped{};
  // Worker-owned resolution. Queue UI reads only immutable requested destination.
  std::filesystem::path resolved_destination;
  // Shared once per sequence artboard; snapshot above holds per-frame metadata.
  std::shared_ptr<const OutputSnapshot> sequence_source;
  OutputFrameRange sequence_range;
  // The range renders into one PNG sprite sheet plus JSON frame data (OUTPUT-006).
  bool sprite_sheet{};
  // Video only: false leaves out the artboard's editorial audio (Storyboard HTML without sound).
  bool audio{true};
  std::optional<OutputCollision> collision;
  // Worker-owned: the Overwrite policy publishes over an existing destination file.
  bool overwrite{};
  [[nodiscard]] const std::filesystem::path& output_path() const noexcept {
    return resolved_destination.empty()?destination:resolved_destination;
  }
};
struct OutputBatch final {
  core::Uuid id{core::make_uuid_v7()};
  std::vector<OutputBatchFile> files;
  std::uint64_t session{};
  bool tracked{}; // Batch reports/retry; ordinary still/Draft retain their workflow.
  OutputCollision collision{OutputCollision::stop};
  unsigned report_sequence{};
  std::filesystem::path last_report;
  bool sequence{};
  struct Sidecar {
    std::size_t first_file{}, file_count{};
    std::filesystem::path prefix;
    OutputJobSummary::Sidecar result;
    bool published{};
  };
  std::vector<Sidecar> sidecars;
  [[nodiscard]] unsigned completed() const noexcept;
  [[nodiscard]] unsigned skipped() const noexcept;
  [[nodiscard]] unsigned processed() const noexcept { return completed()+skipped(); }
  // Worker-only resolution, frozen across retries. Skip is not a verified render.
  void preflight(std::stop_token);
  // Each sidecar is independent of media success. Errors are retained in result.
  void publish_sidecars(std::stop_token);
  // Append-only, atomic no-clobber JSON reports. No stop token: cancellation must
  // still leave an audit record of publication that already won the race.
  void report(std::string_view state, std::string_view diagnostic = {});
  // Worker-only while active; returned metadata owns no document/asset/frame refs.
  [[nodiscard]] OutputJobSummary summary(std::string_view state, std::string_view diagnostic = {},
      std::optional<core::Uuid> active_file = {}, std::string_view phase = {}) const;
};
[[nodiscard]] unsigned output_frame_count(OutputFrameRange);
// Validate the entire requested set before collision resolution can skip/rename it.
// Resolve existing path aliases and file identities without writing. Windows names
// compare ordinally without case; other platforms retain distinct filename case.
void validate_output_destinations(std::span<const std::filesystem::path>);
[[nodiscard]] bool otio_sidecars_available() noexcept;
void validate_otio_sidecar(const RasterExportPreset&, bool range_selected, OutputFrameRange);
// Register exactly one immutable captured shot, never concatenate target artboards.
void add_output_sidecar(OutputBatch&, std::size_t first_file, const std::filesystem::path& prefix);
[[nodiscard]] std::filesystem::path output_frame_filename(const std::filesystem::path& prefix,
                                                         std::int32_t frame, OutputFormat);
[[nodiscard]] OutputBatch make_output_sequence(OutputSnapshot, OutputFrameRange,
                                               const std::filesystem::path& filename_prefix);
// Metadata-only accounting over immutable captures; safe while a worker uses a
// work copy. One shared allowance for running, waiting and retry snapshots.
class OutputQueueBudget final {
 public:
  void add(const OutputSnapshot&);
  void add(const OutputBatch&);
 private:
  unsigned targets_{};
  std::size_t image_bytes_{}, font_bytes_{};
  std::unordered_set<const core::ImagePixels*> images_;
  std::unordered_set<const void*> fonts_;
};
} // namespace vecto::application
