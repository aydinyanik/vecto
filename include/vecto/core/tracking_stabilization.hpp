#pragma once
// Stabilize (docs/features/motion-tracking.md 4.7, 7): a constraint tag on footage that moves the
// plate by the inverse of its tracks' motion relative to the authored Reference Frame, so the
// tracked feature holds still where it is on that frame.
//
// Per tracked frame the targets' motion M is a similarity in the footage's local (aspect-correct)
// space about the reference constellation's weighted centroid: translation = the weighted mean
// displacement of the valid targets; with Rotation or Scale written, rotation and uniform scale
// from the closed-form fit of two or more targets (fewer valid: the nearest fit of the interval,
// the earlier on a tie). Each written component is removed: Lock removes it entirely, Smooth only
// its deviation from a smooth path: the local linear fit over the 2·Smoothing + 1 frames centred on
// the frame (slid inside the valid run near its ends, so smoothing holds up to them and linear pans
// stay exact; it never crosses a lost or excluded frame or another tracked interval; Smoothing 0
// keeps the raw motion), normalized so the Reference Frame shows the plate as it is. The correction C = K ∘ M⁻¹ (K: the motion kept) lives in footage-local space,
// so the footage's own placement and animation are never touched or baked. Auto Scale adds the
// smallest uniform zoom about the plate's centre with which every corrected plate of the
// stabilized range (the clip's source range) still covers the plate's own frame, computed at full
// strength and applied on every frame (lost and untracked ones too, so the zoom never pops);
// Strength and its Fields only blend the result. Scale is uniform: it is removed only while both
// Scale X and Scale Y are on (one alone reports a note).
//
// The per-frame motion, its smoothing sums and the Auto Scale factor are derived data in a
// bounded process-wide memo keyed by the owner identities of the tracker's frame table, the
// targets' samples and Enabled keys, and the tag's settings; a pass then costs O(log runs). An
// entry keeps the series of every Reference Frame it has seen (bounded), so an animated Reference
// Frame never rebuilds while it plays.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
class TrackConstraintLookup;

struct StabilizeCorrection final {
  // Footage-local similarity at full strength, Auto Scale included; empty: the incoming pose holds.
  std::optional<AffineTransform> local;
  Point centre{};          // the plate's centre, footage local (Strength blends about it)
  double auto_scale{1};    // the derived Auto Scale factor (1 when off)
  bool held{};             // Hold: the correction of the nearest stabilized frame of the interval
  std::string problem;     // structural or setup: no track, no sample on the Reference Frame
  std::string note;        // ordinary: lost, not tracked here, Auto Scale limited
  std::vector<std::pair<Uuid, std::string>> target_notes;  // per target entry
};

// The correction of a Stabilize tag on its footage `owner` on the lookup's frame.
[[nodiscard]] StabilizeCorrection stabilize_correction(TrackConstraintLookup&, const ConstraintTag&, const Uuid& owner);
// `correction` blended by `strength` (0..1) from the identity about the plate's centre:
// translation, rotation and log scale scale linearly. Identity without a correction.
[[nodiscard]] AffineTransform stabilize_blend(const StabilizeCorrection&, double strength) noexcept;

// The Strength a Stabilize tag applies with: a forced override (regardless of Enabled and Fields,
// as in the constraint pass), else its Strength while enabled; none when it does not apply.
[[nodiscard]] std::optional<double> stabilize_strength(const ConstraintTag&, std::span<const ConstraintStrengthOverride>) noexcept;
// Graph reads (Track Sample, before the constraint pass): the world-space change D = W ∘ C ∘ W⁻¹
// the footage's applying Stabilize tags make on this frame, over its pre-constraint world `world`
// (identity without Stabilize), from the same correction and Strength rule the pass applies
// (`overrides`: the pass's forced Strengths). Unsupported, with `error`: a Stabilize Strength with
// Field layers, other applying constraint tags on the footage or constraint tags on its ancestors
// (their results exist only after the graph stage).
[[nodiscard]] AffineTransform stabilize_graph_delta(TrackConstraintLookup&, const Uuid& footage, const AffineTransform& world,
                                                    std::string& error,
                                                    std::span<const ConstraintStrengthOverride> overrides = {});

// The source frame (PTS ticks in the tracker's stream time base) footage shows through `tracker`
// on the lookup's frame: the default Reference Frame of a new tag and Set Reference Here.
[[nodiscard]] std::optional<std::int64_t> stabilize_reference_now(TrackConstraintLookup&, const Uuid& tracker);
// The tracked source frame (PTS) nearest `pts` where one of `tracks` of `tracker` (every track when
// empty) has a valid, included sample, the earlier on a tie; none without any. A Reference Frame
// always lands on such a frame (creation, Set Reference Here, typed or reset values). The tag form
// reads the tag's weighted track targets.
[[nodiscard]] std::optional<std::int64_t> stabilize_nearest_tracked(TrackConstraintLookup&, const Uuid& tracker,
                                                                  const std::vector<Uuid>& tracks, std::int64_t pts);
[[nodiscard]] std::optional<std::int64_t> stabilize_nearest_tracked(TrackConstraintLookup&, const ConstraintTag&, std::int64_t pts);
// Source frame numbers for the Reference Frame field: PTS ticks <-> frames from the source's
// origin at its frame rate (the Tracks list's numbering); a number maps to the tracked frame that
// starts there when the tracker holds one.
[[nodiscard]] std::optional<std::int64_t> stabilize_frame_number(const Document&, const Uuid& tracker, std::int64_t pts);
[[nodiscard]] std::optional<std::int64_t> stabilize_frame_pts(const Document&, const Uuid& tracker, std::int64_t number);

// Diagnostics: series built by this process, and the bytes the memo holds now.
[[nodiscard]] std::uint64_t stabilize_series_builds() noexcept;
[[nodiscard]] std::size_t stabilize_memo_bytes() noexcept;
}  // namespace vecto::core
