#pragma once

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/animation_procedure.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <utility>
#include <type_traits>
#include <vector>

namespace vecto::core {

class Document;
struct AuthoredProperty;

struct AnimationPropertyAddress {
  Uuid owner;
  std::string property;
  friend bool operator==(const AnimationPropertyAddress&, const AnimationPropertyAddress&) = default;
};
enum class ComponentKeyCommand { set, clear_key, clear_track, copy, paste, hue_route };
[[nodiscard]] std::vector<Uuid> animation_affected_owners(const Document&, const Uuid&);
[[nodiscard]] bool animation_component_editable(const Document&, const AnimationPropertyAddress&);
// Publish one validated component command with its COMPLETE owner set. This keeps
// intermediate property/key revisions from masquerading as skipped scene edits.
// `rendered` false: the command only changed what canvas overlays read (a Null's rig shape),
// so cached frames keep the published render revision.
void publish_component_edit(Document&, Document, const std::vector<Uuid>& owners, bool rendered = true);
[[nodiscard]] inline std::string gradient_stop_animation_property(
    const Uuid& entry, const Uuid& stop, std::string_view field, bool path = false) {
  return "appearance.entry." + entry.text() + (path ? ".path_stop." : ".stop.") + stop.text() + "." + std::string(field);
}
[[nodiscard]] inline std::string effect_animation_property(const Uuid& effect, std::string_view field) {
  return "effect." + effect.text() + "." + std::string(field);
}

enum class AnimationInterpolation : std::uint8_t { step, linear, spline };
// Reference payloads use canonical UUID strings, but have a distinct validated
// track type: they are never interchangeable with unrestricted text properties.
inline constexpr std::string_view kInstanceSource = "instance.source";
enum class AnimationValueType : std::uint8_t { number, integer, boolean, text, color, reference, optional_reference };

[[nodiscard]] inline std::string appearance_color_animation_property(const Uuid& entry) {
  return "appearance.entry." + entry.text() + ".color";
}
[[nodiscard]] inline bool continuous_animation_type(AnimationValueType type) noexcept {
  return type == AnimationValueType::number || type == AnimationValueType::color;
}

enum class AnimationTangentMode : std::uint8_t { automatic, unified, broken };
struct AnimationTangents final {
  AnimationTangentMode mode{AnimationTangentMode::automatic};
  double incoming{};
  double outgoing{};
  // Horizontal Bezier reach as a fraction of the neighboring key interval.
  double incoming_weight{1.0 / 3.0};
  double outgoing_weight{1.0 / 3.0};
  // Exact subdivision controls: positive normalized time reach, signed value offset.
  // Also represents vertical tangents and controls outside a split interval.
  std::optional<Point> incoming_control{};
  std::optional<Point> outgoing_control{};
  friend bool operator==(const AnimationTangents&, const AnimationTangents&) = default;
};

struct AnimationMotionConnection final {
  double left{0.35};
  double right{0.65};
  friend bool operator==(const AnimationMotionConnection&, const AnimationMotionConnection&) = default;
};
inline constexpr double kMotionConnectionGap = 0.02;
[[nodiscard]] bool valid_motion_connection(const AnimationMotionConnection&) noexcept;

inline constexpr double kAnimationKeyFrameGap = 1e-6;
struct AnimationKey final {
  Uuid id;
  double frame{};  // Continuous frame coordinate, distinct from integer transport.
  AnimationValue value{0.0};
  // Controls the outgoing interval. Discrete tracks always use Step.
  AnimationInterpolation interpolation{AnimationInterpolation::spline};
  AnimationTangents tangents;
  // Arrival profile of this key's outgoing interval (the next key's Incoming side).
  std::optional<AnimationProcedure> procedure;
  // Independent departure profile (this key's Outgoing side).
  std::optional<AnimationProcedure> departure_procedure;
  AnimationMotionConnection motion_connection;
  AnimationKey() = default;
  template<class Time> requires std::is_arithmetic_v<Time>
  AnimationKey(Uuid identity, Time at, AnimationValue authored = 0.0,
      AnimationInterpolation mode = AnimationInterpolation::spline, AnimationTangents handles = {},
      std::optional<AnimationProcedure> arrival = {}, std::optional<AnimationProcedure> departure = {},
      AnimationMotionConnection connection = {})
      : id(std::move(identity)), frame(static_cast<double>(at)), value(std::move(authored)), interpolation(mode),
        tangents(std::move(handles)), procedure(arrival), departure_procedure(departure), motion_connection(connection) {}
  friend bool operator==(const AnimationKey&, const AnimationKey&) = default;
};

[[nodiscard]] const AnimationProcedure* animation_arrival_profile(const AnimationKey&) noexcept;
[[nodiscard]] double sample_animation_transition(const AnimationKey&, double normalized_time) noexcept;
[[nodiscard]] double animation_motion_feature_time(const AnimationKey&, bool departure, double source_time) noexcept;
[[nodiscard]] AnimationProcedure animation_effective_tail_profile(const AnimationKey&) noexcept;

enum class AnimationExtrapolation { hold, continue_slope, repeat, offset_repeat, oscillate };
struct AnimationTrackSettings final {
  AnimationExtrapolation before{AnimationExtrapolation::hold};
  AnimationExtrapolation after{AnimationExtrapolation::hold};
  // Additional cycles on each side. Zero means unlimited; cycles are never expanded into keys.
  std::uint32_t before_repetitions{};
  std::uint32_t after_repetitions{};
  friend bool operator==(const AnimationTrackSettings&, const AnimationTrackSettings&) = default;
};
[[nodiscard]] std::string_view animation_extrapolation_name(AnimationExtrapolation) noexcept;
[[nodiscard]] std::optional<AnimationExtrapolation> parse_animation_extrapolation(std::string_view) noexcept;
[[nodiscard]] bool animation_extrapolation_supported(AnimationValueType, AnimationExtrapolation) noexcept;
[[nodiscard]] bool valid_animation_track_settings(AnimationValueType, const AnimationTrackSettings&) noexcept;

// Timing edits transform all authored keys in scene-frame space, including their tangent rates.
// These are track-editing operations, not recursively animatable document properties.
struct AnimationTrackEdit final {
  std::optional<AnimationExtrapolation> before, after;
  std::optional<std::uint32_t> before_repetitions, after_repetitions;
  std::optional<double> start, duration, offset;
};

struct AnimationTrackRetime final {
  Uuid track;
  double pivot{}, scale{1}, offset{};
};

struct AnimationTrack final {
  Uuid id;
  Uuid owner;
  std::string property;
  AnimationValueType value_type{AnimationValueType::number};
  bool enabled{true};
  std::vector<AnimationKey> keys;
  ColorHueRoute color_hue_route{ColorHueRoute::shortest};
  AnimationTrackSettings settings{};
  friend bool operator==(const AnimationTrack&, const AnimationTrack&) = default;
};

struct TimelineIntent final {
  double fps{30.0};
  std::int32_t playback_start{};
  std::int32_t playback_end{299};
  double shutter_angle{180.0};
  friend bool operator==(const TimelineIntent&, const TimelineIntent&) = default;
};

struct TrackKeyRef final {
  Uuid track;
  Uuid key;
  friend bool operator==(const TrackKeyRef&, const TrackKeyRef&) = default;
};

enum class MotionKeySide { incoming, outgoing, both, selected_intervals };
struct MotionKeyTarget {
  TrackKeyRef ref;
  bool departure{};
  friend bool operator==(const MotionKeyTarget&, const MotionKeyTarget&) = default;
};
[[nodiscard]] std::vector<MotionKeyTarget> motion_key_targets(const Document&,
    const std::vector<TrackKeyRef>&, MotionKeySide, bool include_dormant = false);
[[nodiscard]] std::vector<TrackKeyRef> motion_key_side_targets(const Document&,
    const std::vector<TrackKeyRef>&, MotionKeySide, bool include_dormant = false);
[[nodiscard]] std::vector<TrackKeyRef> procedural_transition_targets(
    const Document&, const std::vector<TrackKeyRef>& selection);

struct KeyMove final {
  TrackKeyRef key;
  double frame{};
  KeyMove() = default;
  template<class Time> requires std::is_arithmetic_v<Time>
  KeyMove(TrackKeyRef ref, Time at) : key(std::move(ref)), frame(static_cast<double>(at)) {}
};

struct AnimationKeyEdit final {
  TrackKeyRef key;
  double frame{};
  AnimationValue value{0.0};
  AnimationTangents tangents;
  std::optional<AnimationInterpolation> interpolation;
  // Replacement outgoing-interval profiles and their connection (Mirror Keys);
  // unset keeps the key's own.
  std::optional<std::optional<AnimationProcedure>> procedure, departure_procedure;
  std::optional<AnimationMotionConnection> motion_connection;
  AnimationKeyEdit() = default;
  template<class Time> requires std::is_arithmetic_v<Time>
  AnimationKeyEdit(TrackKeyRef ref, Time at, AnimationValue authored, AnimationTangents handles = {},
      std::optional<AnimationInterpolation> mode = {})
      : key(std::move(ref)), frame(static_cast<double>(at)), value(std::move(authored)), tangents(std::move(handles)), interpolation(mode) {}
};

[[nodiscard]] bool valid_animation_tangents(const AnimationTangents& tangents) noexcept;
[[nodiscard]] double animation_key_slope(const AnimationTrack& track,
                                        std::size_t index, bool incoming) noexcept;

[[nodiscard]] double animation_spline_value(const AnimationTrack& track,
    std::size_t left_index, double normalized_frame) noexcept;

[[nodiscard]] Point animation_key_control(const AnimationTrack& track,
    std::size_t index, bool incoming) noexcept;
[[nodiscard]] double animation_spline_parameter(double outgoing_reach,
    double incoming_reach, double normalized_frame) noexcept;
[[nodiscard]] bool valid_animation_curve_time(const AnimationTrack& track) noexcept;
// Adds a key at `frame` inside a number track's keyed span without changing its curve,
// splitting a Bezier interval exactly. False, with the track unchanged, when the frame is on
// or next to a key, outside the keyed span, or inside a formula interval.
[[nodiscard]] bool split_animation_track_at(AnimationTrack& track, double frame, const Uuid& key_id);

// A compiled property address: its authored property plus the ids a pattern
// address embeds (transform.prefix.<id>.rotation), in address order, and its
// integer segment (layout.column.<index>.size). A composite address
// (<color address>.component.hue) binds its component as property and the
// wrapped color's descriptor as color; ids and index stay the color's.
struct PropertyBinding final {
  const AuthoredProperty* property{};
  std::array<Uuid, 3> ids{};
  std::uint32_t index{};
  const AuthoredProperty* color{};
  explicit operator bool() const noexcept { return property != nullptr; }
  // The wrapped color's own binding.
  [[nodiscard]] PropertyBinding wrapped() const noexcept { return {color, ids, index}; }
};

struct AnimationSample final {
  Uuid track;
  Uuid owner;
  std::string property;
  AnimationValue value{0.0};
  // Compiled binding from sample_animation_frame(); empty for legacy dispatch.
  PropertyBinding binding{};
  // Composed from layers over the authored value, with no Base track on the channel.
  bool layered_authored_input{};
  friend bool operator==(const AnimationSample& left, const AnimationSample& right) noexcept {
    return left.track == right.track && left.owner == right.owner &&
        left.property == right.property && left.value == right.value;
  }
};

[[nodiscard]] bool finite_animation_value(const AnimationValue& value) noexcept;
[[nodiscard]] bool animation_value_equal(const AnimationValue& left,
                                         const AnimationValue& right) noexcept;
[[nodiscard]] bool animation_property_tweens_integers(
    std::string_view property) noexcept;
// Numeric controls whose physical topology changes only at keyed boundaries.
[[nodiscard]] constexpr bool animation_property_requires_step(std::string_view property) noexcept {
  return property == "fluid.cell_size";
}
// Interpolation rules a compiled track binding supplies without string lookups.
struct AnimationSamplingRules final {
  bool step{};            // Hold each key's value regardless of interpolation.
  bool tween_integers{};  // Integer values interpolate and round.
};
[[nodiscard]] AnimationSamplingRules animation_sampling_rules(std::string_view property) noexcept;
[[nodiscard]] inline std::string freeform_point_animation_property(
    const Uuid& entry, const Uuid& point, std::string_view field) {
  return "appearance.entry." + entry.text() + ".freeform." + point.text() + "." + std::string(field);
}
// Underlying interval evaluation, including procedures but excluding post-key tails.
[[nodiscard]] std::optional<AnimationValue> sample_track_base(
    const AnimationTrack& track, double frame) noexcept;
[[nodiscard]] std::optional<AnimationValue> sample_track_base(
    const AnimationTrack& track, double frame, AnimationSamplingRules rules) noexcept;
[[nodiscard]] double animation_tail_end(const AnimationTrack&, std::size_t source_index) noexcept;
[[nodiscard]] std::optional<std::size_t> animation_tail_source(const AnimationTrack&, double frame) noexcept;
// First visible tail trough (or crest for a decreasing transition), in frames/value units.
[[nodiscard]] std::optional<Point> animation_tail_extremum(const AnimationTrack&, std::size_t source_index) noexcept;
[[nodiscard]] std::optional<AnimationValue> sample_track(
    const AnimationTrack& track, double frame) noexcept;
[[nodiscard]] std::optional<AnimationValue> sample_track(
    const AnimationTrack& track, double frame, AnimationSamplingRules rules) noexcept;
// Signed property units per frame. Undefined at jumps or vertical time tangents.
[[nodiscard]] std::optional<double> sample_track_derivative(
    const AnimationTrack& track, double frame) noexcept;
[[nodiscard]] std::vector<AnimationSample> sample_animation_frame(
    const Document& document, double frame, bool evolve_noise = false,
    std::vector<AnimationSample>* noise_offsets = nullptr,
    const std::function<bool(const Uuid&)>& include_owner = {});
// The noise_offsets of sample_animation_frame(document, frame, true, &noise_offsets): one
// entry per noise signal whose clock runs. Samples only the tracks that drive such a clock.
[[nodiscard]] std::vector<AnimationSample> noise_time_offsets(
    const Document& document, double frame);
[[nodiscard]] std::optional<AnimationValueType> animatable_property_type(
    const Document& document, const Uuid& owner, std::string_view property) noexcept;
[[nodiscard]] std::optional<AnimationValue> animation_base_value(
    const Document& document, const Uuid& owner, std::string_view property) noexcept;
// True when `value` is a valid value of `type` (references must be UUIDv7 text).
[[nodiscard]] bool animation_value_matches(AnimationValueType type, const AnimationValue& value) noexcept;
[[nodiscard]] std::string_view animation_interpolation_name(
    AnimationInterpolation value) noexcept;
[[nodiscard]] std::optional<AnimationInterpolation> parse_animation_interpolation(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view animation_value_type_name(
    AnimationValueType value) noexcept;
[[nodiscard]] std::optional<AnimationValueType> parse_animation_value_type(
    std::string_view value) noexcept;

// Applies already-sampled values to a disposable evaluation snapshot. The
// snapshot may be reused across frames while its source document revision is
// unchanged; authoritative source intent is never mutated.
void apply_animation_samples(
    Document& snapshot, const std::vector<AnimationSample>& samples,
    std::uint64_t evaluation_revision,
    const std::vector<Uuid>& changed_owners);


}  // namespace vecto::core
