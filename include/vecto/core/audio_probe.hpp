#pragma once
#include "vecto/core/audio_fx.hpp"
#include <memory>
#include <stop_token>

namespace vecto::core {
// Local composition scene time (not retimed source time). Position is world space.
struct AudioProbeStatus final {
  bool active{}, closed{};
  Point position{};
  double normalized_length{}, clip_start_seconds{}, clip_end_seconds{};
  std::string diagnostic;
};
// Structural Field capability; unavailable CPU resources are diagnosed during preparation.
[[nodiscard]] bool audio_field_point_supported(FieldKind) noexcept;
[[nodiscard]] AudioProbeStatus audio_probe_status(const Document&, const AudioProbeSelection&, double scene_frame);
// Includes layer-position fallback and unavailable Field/curve diagnostics for a chain.
[[nodiscard]] std::string audio_probe_diagnostic(const Document&, const AudioFxSelection&, double scene_frame);

struct AudioProbeArcPoint final {
  bool valid{}, closed{};
  Point position{}, normal{}; // Evaluated world space; unit left normal, independent of Reverse.
  double normalized_arc{};   // Closed: [0,1). Open: [0,1].
  std::string diagnostic;
};
struct AudioProbeNearestArc final {
  bool valid{}, closed{};
  Point position{}, normal{};
  double normalized_arc{}, distance{}; // Distance in world units.
  std::string diagnostic;
};
struct AudioProbeHandleArcs final {
  bool valid{}, closed{};
  double start{}, end{}, offset{};
  std::string diagnostic;
};
// Non-realtime, current-frame evaluated geometry. Closed arcs wrap, open arcs clamp.
[[nodiscard]] AudioProbeArcPoint audio_probe_arc_point(const Document&, const AudioProbeSelection&,
    double scene_frame, double normalized_arc);
// Closed results unwrap to the equivalent arc nearest previous_arc (if supplied),
// making dragging continuous across the seam. Open results remain in [0,1].
[[nodiscard]] AudioProbeNearestArc audio_probe_nearest_arc(const Document&, const AudioProbeSelection&,
    double scene_frame, Point world_point, std::optional<double> previous_arc = {});
// Raw display arcs: Start+Offset, End+Offset, Offset (relative to arc zero).
// Feed these to arc_point for wrap/clamp. Labels retain property identity under
// Reverse (traversal begins at End); Laps/Tempo repeat the same handle window.
[[nodiscard]] AudioProbeHandleArcs audio_probe_handle_arcs(const Document&, const AudioProbeSelection&,
    double scene_frame);
// One evaluated-geometry entry, invalidated by document/frame/selection changes.
// Reuse during a drag; own on one non-audio thread and discard when hidden.
class AudioProbeArcCache final {
 public:
  AudioProbeArcCache();
  ~AudioProbeArcCache();
  [[nodiscard]] AudioProbeArcPoint point(const Document&, const AudioProbeSelection&, double scene_frame, double arc);
  [[nodiscard]] AudioProbeNearestArc nearest(const Document&, const AudioProbeSelection&, double scene_frame,
      Point world_point, std::optional<double> previous_arc = {});
  [[nodiscard]] AudioProbeHandleArcs handles(const Document&, const AudioProbeSelection&, double scene_frame);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

struct AudioProbeWaveformSample final {
  Point position{}, normal{}; // World space; normal is unit length, independent of Direction.
  double clip_seconds{};     // Presentation seconds relative to this clip's start.
  float minimum{}, maximum{};
  bool starts_run{};         // Never connect across a lap boundary (or a skipped lap).
  bool clips{};              // Effective peak strictly exceeds 1 (0 dBFS), before output limiting.
};
struct AudioProbeWaveform final {
  std::vector<AudioProbeWaveformSample> samples; // Clip-time order, including repeated traversals.
  std::optional<std::size_t> playhead;
  std::optional<Point> seam, seam_normal; // Closed curve's arc zero, regardless of Offset.
  bool closed{}, peaks_pending{}, capped{};
  std::string diagnostic;
};
// Non-realtime editor query. Mapping/geometry are sampled at the current scene
// frame; gain is sampled at each column's presentation time, with Field probes.
// Source peak buckets are conservative at their published resolution. Amplitudes
// include Clip Gain and Gain FX only: no filters, fades, mute, limiter or DSP tails.
// world_spacing is a screen distance converted to world units by the caller.
// At most min(max_samples, 65536) columns; cancelled queries return no columns.
[[nodiscard]] AudioProbeWaveform audio_probe_waveform(const Document&, const AudioProbeSelection&,
    double scene_frame, double world_spacing, std::size_t max_samples, std::stop_token = {});

// One bounded repaint entry. Own one per visible probe; discard when hidden.
// Includes document and published-peak invalidation. No ambient/global cache.
// Returned data remains valid until the next query; call on one non-audio thread.
class AudioProbeWaveformCache final {
 public:
  AudioProbeWaveformCache();
  ~AudioProbeWaveformCache();
  [[nodiscard]] const AudioProbeWaveform& query(const Document&, const AudioProbeSelection&,
      double scene_frame, double world_spacing, std::size_t max_samples, std::stop_token = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
