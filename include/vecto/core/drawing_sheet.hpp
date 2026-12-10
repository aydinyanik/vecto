#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/drawing_scan.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// A Drawing Layer is a Group whose direct children are its drawings (cels):
// Paint Layers, vector Groups or mixed groups with sublayers. The child UUID is
// the stable drawing ID. Exposures assign one drawing, or an explicit blank, to
// half-open [start, end) frame intervals of the owning artboard's timeline;
// sampling is discrete (subframes floor) and interpolates drawings only across
// a live tween span. Holds and Reuse share one drawing; Duplicate creates an
// independent child whose Paint Layer tiles are shared copy-on-write.
inline constexpr std::size_t kMaximumDrawingExposures = 100000;
inline constexpr std::int32_t kDrawingFrameLimit = 10000000;
inline constexpr std::size_t kMaximumPinnedDrawings = 32;

// Live shape tween (docs/features/shape-tween.md section 4): the exposure's drawing
// morphs into the next exposure's drawing over its frames. Timing structure like the
// exposure itself: saved and undoable, never animated. Ease Out (at A) and Ease In
// (at B) shape a cubic timing curve; 0 at both ends is linear. Step holds every
// in-between for one, two or three frames.
inline constexpr std::int32_t kMaximumTweenStep = 3;
struct DrawingTween final {
  Uuid id;
  double ease_out{}, ease_in{};
  std::int32_t step{1};
  Uuid easing_layer{}, easing_source{};  // stable source layer/tween; only ease values follow it
  friend bool operator==(const DrawingTween&, const DrawingTween&) = default;
};
class Document;
[[nodiscard]] DrawingTween resolved_drawing_tween(const Document&, const DrawingTween&);
[[nodiscard]] bool valid_drawing_tween(const DrawingTween&) noexcept;

struct DrawingExposure final {
  std::int32_t start{}, end{};
  Uuid drawing;  // empty: explicit blank
  std::optional<DrawingTween> tween{};
  friend bool operator==(const DrawingExposure&, const DrawingExposure&) = default;
};

// Timeline selection of one exposure: its Drawing Layer and start frame.
struct DrawingExposureRef final {
  Uuid layer;
  std::int32_t start{};
  friend bool operator==(const DrawingExposureRef&, const DrawingExposureRef&) = default;
};

// Animator's mark on a drawing (not a property keyframe): key poses, breakdowns,
// inbetweens and special inbetweens. Belongs to the drawing, so every exposure
// of a reused drawing shares it.
enum class DrawingRole : std::uint8_t { none, key, breakdown, inbetween, special };
inline constexpr std::uint8_t kDrawingRoleCount = 5;
// Set of roles for onion and navigation filters; 0 accepts every drawing.
using DrawingRoleMask = std::uint8_t;
[[nodiscard]] constexpr DrawingRoleMask drawing_role_bit(DrawingRole role) noexcept {
  return DrawingRoleMask(1u << std::uint8_t(role));
}
struct DrawingRoleEntry final {
  Uuid drawing;
  DrawingRole role{DrawingRole::none};
  friend bool operator==(const DrawingRoleEntry&, const DrawingRoleEntry&) = default;
};

// Lip-sync chart (docs/features/painting-and-animation.md section 6): exposures stay
// the only timing, so phoneme labels are read back from drawings; never animated.
inline constexpr std::size_t kMaximumMouthPhonemes = 64;
inline constexpr std::size_t kMaximumMouthLabel = 32;
struct MouthPhoneme final {
  std::string label;
  Uuid drawing;
  friend bool operator==(const MouthPhoneme&, const MouthPhoneme&) = default;
};
struct MouthChart final {
  std::vector<MouthPhoneme> phonemes;
  Uuid dialogue;
  friend bool operator==(const MouthChart&, const MouthChart&) = default;
};
// Preston Blair's ten mouths, unassigned.
[[nodiscard]] MouthChart preston_blair_mouth_chart();
// Labels of the phonemes mapped to `drawing`, joined with "/"; empty when none.
[[nodiscard]] std::string mouth_labels(const MouthChart&, const Uuid& drawing);
[[nodiscard]] bool valid_mouth_label(std::string_view label) noexcept;
class Document;
// An editorial audio clip or a Sound: what a chart's dialogue may name.
[[nodiscard]] bool is_dialogue_source(const Document&, const Uuid&) noexcept;

// Keyable Show Drawing selection (rigging Stage 10c): a drawing of the layer shown
// instead of the exposures, for mouths and blinks driven by keys or Poses. Step only.
inline constexpr std::string_view kDrawingShow = "drawing.show";

// Timing takes (Stage 12b): named alternative exposure sets sharing the layer's
// drawings. While a layer has takes, `takes[active_take]` names the exposures in use
// (its own list stays empty) and the other takes keep theirs. Structural, like the
// exposures; not animated.
inline constexpr std::size_t kMaximumDrawingTakes = 32;
inline constexpr std::size_t kMaximumTakeName = 64;
struct DrawingTake final {
  std::string name;
  std::vector<DrawingExposure> exposures;
  friend bool operator==(const DrawingTake&, const DrawingTake&) = default;
};

// Drawings inserted from a library asset (Stage 12c): `drawing` of this layer is the
// copy of the asset's drawing `source`. Linked insertion reuses these copies.
inline constexpr std::size_t kMaximumAssetId = 256;
struct DrawingLibraryLink final {
  std::string asset;
  Uuid source, drawing;
  friend bool operator==(const DrawingLibraryLink&, const DrawingLibraryLink&) = default;
};

struct DrawingSheetIntent final {
  std::vector<DrawingExposure> exposures;  // sorted by start, non-overlapping
  Uuid show;                               // drawing.show; empty follows the exposures
  std::vector<DrawingRoleEntry> roles;     // sorted by drawing ID, never `none`
  bool onion{true};                        // shows onion skin when it is on (display only)
  std::optional<MouthChart> mouth_chart;
  // Scanned drawings (Stage 12a): Paper Cleanup and the last register marks.
  std::optional<ScanCleanup> scan_cleanup;
  std::optional<ScanRegistration> scan_registration;
  std::vector<DrawingTake> takes;  // empty: one unnamed take
  std::uint32_t active_take{};
  std::vector<DrawingLibraryLink> library_links;
  friend bool operator==(const DrawingSheetIntent&, const DrawingSheetIntent&) = default;
};

[[nodiscard]] bool valid_drawing_sheet(const DrawingSheetIntent&) noexcept;
// A Drawing Layer of imported scans: one carrying Paper Cleanup settings.
[[nodiscard]] bool scanned_drawing_layer(const Document&, const Uuid&) noexcept;
// Index of the exposure covering `frame` (floored), if any. O(log n).
[[nodiscard]] std::optional<std::size_t> drawing_exposure_at(const DrawingSheetIntent&, double frame) noexcept;
// The drawing shown at `frame`; empty for a blank, gap or unassigned frame.
[[nodiscard]] Uuid exposed_drawing(const DrawingSheetIntent&, double frame) noexcept;
// The drawing a sampled sheet shows: its Show Drawing selection, else key cel A on a
// tween in-between, else the exposure.
[[nodiscard]] Uuid shown_drawing(const DrawingSheetIntent&, double frame) noexcept;

// Assigns `drawing` (empty = blank) to [start, end), trimming or splitting
// overlapped exposures and merging nothing implicitly. Returns false when the
// interval is empty, out of range or the sheet would exceed its limits. A trimmed
// exposure's tween stays with its part that keeps the original end.
[[nodiscard]] bool assign_drawing_exposure(DrawingSheetIntent&, std::int32_t start, std::int32_t end, const Uuid& drawing);
// The same, keeping `exposure`'s tween (moves and copies of whole exposures).
[[nodiscard]] bool assign_drawing_exposure(DrawingSheetIntent&, const DrawingExposure& exposure);

// Tween spans. A tween is live when the next exposure (gaps between them skipped)
// shows a different, non-blank drawing; the span then runs from key cel A's start to
// key cel B's start, filling A's hold and the empty frames after it. Otherwise A holds
// for its own exposure (broken tween).
[[nodiscard]] bool drawing_tween_live(const DrawingSheetIntent&, std::size_t exposure) noexcept;
// The frame after exposure `exposure`'s span: key cel B's start while its tween is
// live, else the exposure's own end.
[[nodiscard]] std::int32_t drawing_tween_end(const DrawingSheetIntent&, std::size_t exposure) noexcept;
// The exposure whose tween span covers `frame` (its key cel A or an in-between, in a
// gap too), live or broken.
[[nodiscard]] std::optional<std::size_t> drawing_tween_span_at(const DrawingSheetIntent&, double frame) noexcept;
// Eased progress in [0, 1] of `tween` on [start, end) at `frame`: raw progress
// quantized by Step (continuous between frames on ones), then the timing curve.
[[nodiscard]] double drawing_tween_progress(const DrawingTween&, std::int32_t start, std::int32_t end,
                                            double frame) noexcept;
// The timing curve alone: raw progress to eased progress.
[[nodiscard]] double drawing_tween_ease(double ease_out, double ease_in, double raw) noexcept;
struct DrawingTweenFrame final {
  std::size_t exposure{};
  Uuid id, from, to;
  double progress{};
  friend bool operator==(const DrawingTweenFrame&, const DrawingTweenFrame&) = default;
};
// The live in-between shown at `frame`; none on key cels, holds, broken tweens and
// while Show Drawing overrides the exposures.
[[nodiscard]] std::optional<DrawingTweenFrame> drawing_tween_at(const DrawingSheetIntent&, double frame) noexcept;
[[nodiscard]] std::optional<DrawingTweenFrame> drawing_tween_at(const Document&, const DrawingSheetIntent&, double frame);
// Frames inside live tween spans where the shown in-between changes (every Step).
[[nodiscard]] std::vector<std::int32_t> drawing_tween_frames(const DrawingSheetIntent&);
// Removes the tween into the exposure starting at `frame` (key cel B) from the exposure before it.
void drop_drawing_tween_into(DrawingSheetIntent&, std::int32_t frame) noexcept;
// Interval a new assignment at `frame` covers: the rest of the covering
// exposure, or `length` frames in a gap without overwriting the next exposure.
[[nodiscard]] std::pair<std::int32_t, std::int32_t> drawing_assignment_range(
    const DrawingSheetIntent&, std::int32_t frame, std::int32_t length) noexcept;
// Makes `to` the drawing wherever the sheet names `from`: exposures in every take,
// Show Drawing, roles, mouth chart and library links.
void replace_drawing_references(DrawingSheetIntent&, const Uuid& from, const Uuid& to);
// Removes assignments in [start, end), leaving a gap.
void remove_drawing_exposure(DrawingSheetIntent&, std::int32_t start, std::int32_t end);
// Index of the hold starting at `frame` when a hold of the same drawing ends there.
[[nodiscard]] std::optional<std::size_t> drawing_hold_seam(const DrawingSheetIntent&, std::int32_t frame) noexcept;
// Joins the exposure covering `frame` with touching neighbours of the same drawing.
void join_drawing_holds(DrawingSheetIntent&, std::int32_t frame);
// Ordered distinct drawing changes: the start frames where the exposed drawing
// differs from the previous frame. Used for drawing navigation and playback holds.
[[nodiscard]] std::vector<std::int32_t> drawing_change_frames(const DrawingSheetIntent&);
[[nodiscard]] DrawingRole drawing_role(const DrawingSheetIntent&, const Uuid& drawing) noexcept;
// Sets (or with `none` clears) a drawing's role, keeping `roles` sorted.
void set_drawing_role(DrawingSheetIntent&, const Uuid& drawing, DrawingRole role);
[[nodiscard]] bool drawing_role_accepted(const DrawingSheetIntent&, const Uuid& drawing, DrawingRoleMask mask) noexcept;

// Onion skin around `frame`, skipping blanks, the exposed drawing, repeats and
// drawings outside `roles`, with signed distance (-1 nearest previous). Drawings
// mode takes the nearest distinct drawings; Frames mode what is exposed every
// `step` frames, so a held drawing keeps its place in time.
enum class OnionMode : std::uint8_t { drawings, frames };
struct OnionQuery final {
  std::int32_t before{1}, after{1};
  OnionMode mode{OnionMode::drawings};
  std::int32_t step{2};
  DrawingRoleMask roles{};
  friend bool operator==(const OnionQuery&, const OnionQuery&) = default;
};
[[nodiscard]] std::vector<std::pair<Uuid, std::int32_t>> onion_drawings(
    const DrawingSheetIntent&, double frame, const OnionQuery& query);

// Timing edits (Stage 4a). Each works on a copy and returns false without
// changing the sheet when the result leaves the frame range or the limits.
// Places copies of `sources`, overwriting what they land on: frame f maps to
// f + offset, or with `mirror` cell c maps to offset - 1 - c (reversed order).
// `placed` receives the new exposures' starts.
[[nodiscard]] bool place_drawing_exposures(DrawingSheetIntent&, const std::vector<DrawingExposure>& sources,
    std::int64_t offset, bool mirror, std::vector<std::int32_t>* placed = nullptr);
// Shifts exposures at or after `frame` by `count` frames; one covering it holds longer.
[[nodiscard]] bool insert_drawing_time(DrawingSheetIntent&, std::int32_t frame, std::int32_t count);
// Deletes the frames [start, end) and pulls later exposures back.
void remove_drawing_time(DrawingSheetIntent&, std::int32_t start, std::int32_t end);
// Gives the exposures starting at `starts` the matching `lengths`, rippling
// later exposures (gaps keep their size). `resulting` maps each start in order.
[[nodiscard]] bool retime_drawing_exposures(DrawingSheetIntent&, const std::vector<std::int32_t>& starts,
    const std::vector<std::int32_t>& lengths, std::vector<std::int32_t>* resulting = nullptr);

// Editor session options for frame-by-frame drawing; never authored animation.
struct DrawingSessionSettings final {
  std::int32_t exposure{2};       // frames per new cel/blank (2 = on twos)
  bool auto_create_cel{true};     // painting a blank/gap creates a cel first
  bool onion{};                   // onion skin of neighbouring drawings
  std::int32_t onion_before{1}, onion_after{1};
  OnionMode onion_mode{OnionMode::drawings};
  std::int32_t onion_step{2};     // Frames mode: frames between ghosts
  DrawingRoleMask onion_roles{};  // 0: every drawing
  double onion_before_opacity{0.3}, onion_after_opacity{0.3};
  Color onion_before_tint{214, 64, 64, 255}, onion_after_tint{40, 156, 84, 255};
  DrawingRoleMask flip_roles{};   // Previous/Next and hold-to-flip; 0: every drawing
  // Pinned drawings stay visible as ghosts on every frame where they are not
  // exposed (light table references); editor state, at most kMaximumPinnedDrawings.
  std::vector<Uuid> pinned;
  double pinned_opacity{0.35};
  Color pinned_tint{70, 120, 220, 255};
  // Shift-and-trace: canvas drags move, rotate (Shift) or scale (Alt) these ghosts.
  enum class TraceGhosts : std::uint8_t { all, previous, next, pinned };
  bool shift_trace{};
  TraceGhosts trace_ghosts{TraceGhosts::all};
  friend bool operator==(const DrawingSessionSettings&, const DrawingSessionSettings&) = default;
};
}  // namespace vecto::core
