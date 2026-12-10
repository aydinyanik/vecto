#pragma once
// API-024 editorial (docs/slices/API-024-editorial.md): a side-effect free describe of explicit artboards' markers,
// media clip timing and audio output, and one native editorial command per edit: markers (TimelineCommands), clip
// timing in one target transaction and Retime Mode (EditorialCommands), artboard audio output (ArtboardCommands)
// and exposure sheets written to an explicit path. OTIO import/export run as desktop jobs (Qt adapter).
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/video_intent.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kEditorialArtboards = 16, kEditorialDescribedMarkers = 1024,
                             kEditorialDescribedClips = 256, kEditorialClipEdits = 64;
inline constexpr std::uintmax_t kEditorialOtioBytes = 32ull * 1024 * 1024;  // File › Import OpenTimelineIO's limit

struct EditorialMarkerView final {
  std::string id, name, color;
  std::int32_t frame{}, duration{};
  double start_seconds{}, duration_seconds{};
};
struct EditorialClipView final {
  std::string id, name;
  bool audio{};  // an editorial audio clip (else video)
  double start{}, source_in{}, source_out{}, end{}, source_duration{}, fps{};
  VideoRetimeMode mode{VideoRetimeMode::speed};
  double speed{100};
  bool has_audio{}, locked{};
  std::optional<double> gain;  // with `muted`, only for clips with editorial audio
  bool muted{};
  bool editorial{}, missing_reference{};
  std::vector<EditorialMarkerView> markers;  // OTIO media markers (read-only)
};
struct EditorialArtboardView final {
  std::string id, name;
  bool active{};
  double fps{};
  std::int32_t playback_start{}, playback_end{};
  std::optional<std::pair<double, double>> editorial;  // imported container: origin, duration (seconds)
  std::vector<EditorialMarkerView> markers;
  std::vector<EditorialClipView> clips;
  bool limiter{}, limiter_keyed{}, ceiling_keyed{};
  double ceiling_db{};
  bool truncated{};
};
struct EditorialDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<EditorialArtboardView> artboards;
  AutomationState state;
};

enum class EditorialEditKind { marker_set, marker_delete, clip_timing, retime_mode, audio_output, exposure_sheet };
struct EditorialClipTimingSpec final {
  std::string clip;
  std::optional<double> start, source_in, source_out;
};
struct EditorialEditRequest final {
  EditorialEditKind kind{EditorialEditKind::marker_set};
  std::optional<std::string> artboard;  // markers, audio output, exposure sheet (default: active)
  std::optional<std::string> marker;    // marker_set (edit) / marker_delete
  std::optional<std::int32_t> frame;    // marker_set start; audio_output key frame
  std::optional<std::int32_t> duration; // marker_set
  std::optional<std::string> name, color;
  std::vector<EditorialClipTimingSpec> timing;  // clip_timing
  std::vector<std::string> clips;               // retime_mode
  VideoRetimeMode mode{VideoRetimeMode::speed}; // retime_mode
  std::optional<bool> limiter;                  // audio_output (exactly one of limiter/ceiling)
  std::optional<double> ceiling;
  std::filesystem::path path;                   // exposure_sheet (.csv / .xdts)
  bool overwrite{};
};
struct EditorialEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::string marker;  // marker_set: the added/edited marker
  std::size_t bytes{}, columns{}, frames{};  // exposure_sheet
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
// File › Import OpenTimelineIO's source checks: absolute, normalized, `.otio`, a regular nonempty file ≤ 32 MiB.
[[nodiscard]] std::optional<LifecycleRefusal> validate_otio_source(const std::filesystem::path&);
// File › Export Editable OpenTimelineIO's destination: `.otio`, plus validate_output_destination.
[[nodiscard]] std::optional<LifecycleRefusal> validate_otio_destination(const std::filesystem::path&, bool overwrite);
}  // namespace vecto::core
