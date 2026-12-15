#pragma once
#include "vecto/core/automata_intent.hpp"
#include "vecto/core/color_range_field.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/growth_field.hpp"
#include "vecto/core/depth_ai_field.hpp"
#include "vecto/core/optical_flow_field.hpp"
#include "vecto/core/curvature_settings.hpp"
#include "vecto/core/object_field_settings.hpp"
#include "vecto/core/path_field_settings.hpp"
#include "vecto/core/population_field_settings.hpp"
#include "vecto/core/time_field.hpp"
#include "vecto/core/modifier_input_intent.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/image_channel.hpp"
#include "vecto/core/paint_field.hpp"
#include "vecto/core/selection_set.hpp"
#include "vecto/core/sound_effector.hpp"
#include "vecto/core/text_typography_intent.hpp"

namespace vecto::core {

using TextEffectorValue = std::variant<double, bool, std::string, Color>;
using TextEffectorValues = std::map<std::string, TextEffectorValue, std::less<>>;

enum class EffectorKind : std::uint8_t {
  plain, random, step, shader, target, spline, delete_members, sampler, sound, text
};
enum class SamplerOutput : std::uint8_t { color, scalar };
enum class SamplerChannel : std::uint8_t { red, green, blue, alpha, luminance, hue, saturation, value };
[[nodiscard]] std::string_view sampler_output_name(SamplerOutput) noexcept;
[[nodiscard]] std::string_view sampler_channel_name(SamplerChannel) noexcept;
[[nodiscard]] std::optional<SamplerOutput> parse_sampler_output(std::string_view) noexcept;
[[nodiscard]] std::optional<SamplerChannel> parse_sampler_channel(std::string_view) noexcept;
enum class EffectorAimAxis : std::uint8_t { positive_x, negative_x, positive_y, negative_y };
enum class SplineEffectorOrientation : std::uint8_t { fixed, tangent };
enum class SplineSingleCopyPosition : std::uint8_t { start, middle, end };
enum class TextEffectorGrouping : std::uint8_t { character, word, line };
enum class GeneratedMemberTransformSpace : std::uint8_t {
  member, effector, document, distribution
};
enum class GeneratedMemberAnchor : std::uint8_t {
  pivot,
  top_left,
  top_center,
  top_right,
  left,
  center,
  right,
  bottom_left,
  bottom_center,
  bottom_right,
  baseline
};
enum class ComponentDomain : std::uint8_t { point, curve_segment, placement_point };
enum class ComponentResourceKind : std::uint8_t { selection_set, weight_map };
struct ComponentWeight final {
  std::string component_id;
  double value{};
  friend bool operator==(const ComponentWeight&, const ComponentWeight&) = default;
};
struct ComponentResourceIntent final {
  Uuid id;
  std::string name;
  ComponentDomain domain{ComponentDomain::placement_point};
  ComponentResourceKind kind{ComponentResourceKind::selection_set};
  std::vector<std::string> topology_ids;
  std::vector<std::string> member_ids;
  std::vector<ComponentWeight> weights;
  friend bool operator==(const ComponentResourceIntent&, const ComponentResourceIntent&) = default;
};
enum class FieldKind : std::uint8_t { linear, radial, ellipse, rectangle, path, noise, random, image, selection_set, index, time, paint, sound, point, particle_property, color_range, optical_flow, object, curvature, automata_data, growth, depth_ai, data_source };
inline constexpr FieldKind kLastFieldKind = FieldKind::data_source;

struct EffectorChannels final {
  Point position{};
  double rotation{};
  Point scale{};
  // Decode-only compatibility for documents authored before Delete Effectors.
  // New editing surfaces never author this channel.
  double legacy_density{};
  double source_offset{};
  // Frames a Cloner member lags behind its source animation (negative: ahead).
  double time_offset{};
  // Places a generated member moves forward (positive) or back in its generator's paint order.
  double draw_order{};
  double opacity{};
  double value{};
  double hue{};
  double saturation{};
  double lightness{};
  // Depth outputs; they move clones only inside a 3D Layer.
  double position_z{};
  double rotation_x{};
  double rotation_y{};
  double scale_z{};
  friend bool operator==(const EffectorChannels&, const EffectorChannels&) = default;
};

enum class FieldLayerKind : std::uint8_t { source, group, remap, rescale, math, clamp, invert, echo };
enum class FieldEchoResponse : std::uint8_t { trail, spring, trail_spring };
inline constexpr std::int64_t kMaxFieldEchoFrames = 120;
inline constexpr std::size_t kMaxFieldHistoryFrames = 4096;
enum class FieldLayerMode : std::uint8_t { mask, value };
// Text (data-sources.md 9.4, 9.5): a Text object's Text Content layers; other owners ignore it.
enum class FieldValueType : std::uint8_t { scalar, vector2, color, text };
// Where a consumer inside a Cloner samples the Field. Document samples where the source
// is authored, so every copy shares one result. Nearest Clone samples where the nearest
// enclosing Cloner places each copy; Final Clone composes every enclosing Cloner.
enum class FieldCloneSpace : std::uint8_t { document, nearest_clone, final_clone };
// Where an owner reads this layer (field_point_modes.hpp lists the owners and modes).
// Whole Object reads it once for the owner's whole input; Per Object once per input
// object; Per Point at each point's un-driven position. Automatic is the owner's
// default per setting. Per Object comes last so stored values keep their meaning.
enum class FieldPointSampling : std::uint8_t { automatic, whole_object, per_point, per_object };
// Per Point detail. Smooth bends straight edges with the Field and adds curve points
// where it varies; Fast keeps edges straight between corners and curves at their base
// points, at constant cost. A shape is Fast when any of its Per Point layers is.
enum class FieldPointDetail : std::uint8_t { smooth, fast };
// Which signal this layer reads from a Growth Field. Field uses the Field's own Output; the
// others follow GrowthOutput's order, so one Field can drive parameters with different outputs.
enum class FieldGrowthOutput : std::uint8_t { field, reveal, age, front, arrival, speed_map, direction };

struct FieldLayerInsertion final {
  Uuid owner;
  std::optional<Uuid> parent;
  std::size_t index{}; // Sibling gap, matching the visible layer hierarchy.
};

struct FieldAssignment final {
  Uuid field_id;
  FieldBlendMode blend_mode{FieldBlendMode::replace};
  double strength{1.0};
  // Stable property IDs selected by this assignment. "*" means every
  // field-aware attribute exposed by the owner; an empty list means none.
  std::vector<std::string> target_properties{"*"};
  // Owner-local layer identity, independent of the reusable source. The ordered
  // list is a tree through parent_id; only groups may own layers.
  Uuid id{make_uuid_v7()};
  std::optional<Uuid> parent_id{};
  FieldLayerKind kind{FieldLayerKind::source};
  FieldLayerMode mode{FieldLayerMode::mask};
  FieldValueType value_type{FieldValueType::scalar};
  FieldCloneSpace clone_space{FieldCloneSpace::document};
  FieldPointSampling point_sampling{FieldPointSampling::automatic};
  // Audio consumers resolve this zero-based position in their own clip's probes.
  std::int64_t probe_position{};
  FieldPointDetail point_detail{FieldPointDetail::smooth};
  FieldGrowthOutput growth_output{FieldGrowthOutput::field};
  Point vector_low{}, vector_high{1.0, 1.0};
  Color color_low{0, 0, 0, 255}, color_high{255, 255, 255, 255};
  bool enabled{true};
  std::string name{};
  double low{};
  double high{1.0};
  double input_low{};
  double input_high{1.0};
  std::vector<SplineProfilePoint> remap{};
  FieldEchoResponse echo_response{FieldEchoResponse::trail};
  std::int64_t echo_frames{12};
  double echo_fade{0.5};
  double echo_spring{12.0}; // Undamped cycle time, in timeline frames.
  double echo_damping{0.35};
  friend bool operator==(const FieldAssignment&, const FieldAssignment&) = default;
};

[[nodiscard]] bool valid_field_layers(const std::vector<FieldAssignment>& layers) noexcept;
[[nodiscard]] std::vector<FieldAssignment> field_layers_for_target(
    const std::vector<FieldAssignment>& layers, std::string_view property);

struct EffectorAssignment final {
  Uuid effector_id;
  double strength{1.0};
  std::optional<Uuid> selection_id;
  std::optional<Uuid> weight_map_id;
  // Generator-to-Effector relationship metadata. Text additionally uses the
  // grouping value; other generators ignore it.
  GeneratedMemberAnchor member_anchor{GeneratedMemberAnchor::pivot};
  TextEffectorGrouping text_grouping{TextEffectorGrouping::character};
  friend bool operator==(const EffectorAssignment&, const EffectorAssignment&) = default;
};

// Shared authored sound source; fields expose its single, population-independent value.
struct SoundObjectIntent : VectoObjectIntent {
  using VectoObjectIntent::VectoObjectIntent;
  SoundRhythmIntent sound;
  std::vector<SplineProfilePoint> sound_envelope;
  SoundSignal sound_signal{SoundSignal::rhythm};
  SoundAudioIntent sound_audio;
  std::vector<SplineProfilePoint> sound_response;
  std::vector<SoundBeatMarker> sound_beats;
  friend bool operator==(const SoundObjectIntent&, const SoundObjectIntent&) = default;
};

[[nodiscard]] bool valid_sound_intent(const SoundObjectIntent&) noexcept;
[[nodiscard]] bool sound_field_property(std::string_view property) noexcept;

struct EffectorIntent final : SoundObjectIntent {
  TextEffectorValues text_outputs;
  std::vector<SelectionSetRef> text_selections;
  EffectorIntent() : SoundObjectIntent("Plain Effector") {}
  EffectorKind kind{EffectorKind::plain};
  EffectorChannels channels;
  bool use_value{};
  bool position_enabled{true};
  bool rotation_enabled{true};
  bool scale_enabled{true};
  bool uniform_scale{}; // Use X amplitude/sample for both output scale axes.
  bool wrap_along{};
  bool wrap_across{};
  // Shared Effector behavior. Output channels can transform around each member,
  // in the Effector object's coordinates, or in document-aligned coordinates.
  GeneratedMemberTransformSpace transform_space{GeneratedMemberTransformSpace::member};
  std::vector<FieldAssignment> fields;

  // Random Effector.
  std::int32_t random_seed{};
  double random_phase{};
  double random_speed{}; // Phase units per timeline second.
  bool random_loop_phase{};

  // Step Effector.
  double step_start{};
  double step_end{1.0};
  std::vector<SplineProfilePoint> step_progress_remap;

  // Noise Effector. shader_* names remain stable serialization/property keys.
  ScalarNoiseSettings shader_noise;
  Point shader_size{200.0, 200.0};
  double shader_phase{};
  bool shader_loop_phase{};

  // Sampler Effector. The probe is an owned, non-rendering Path child;
  // its geometry and animation use the ordinary Path editing contract.
  SamplerOutput sampler_output{SamplerOutput::color};
  SamplerChannel sampler_channel{SamplerChannel::luminance};
  std::vector<SplineProfilePoint> sampler_remap;
  // Target Effector.
  std::optional<Uuid> target_node_id;
  Point target_point{};
  EffectorAimAxis target_axis{EffectorAimAxis::positive_x};

  // Spline Effector.
  std::optional<Uuid> spline_path_id;
  std::uint32_t spline_contour{};
  double spline_start{};
  double spline_end{1.0};
  double spline_along_offset{};
  double spline_normal_offset{};
  bool spline_loop{};
  SplineEffectorOrientation spline_orientation{SplineEffectorOrientation::fixed};
  bool spline_reverse{};
  double spline_offset_variation{};
  double spline_normal_offset_variation{};
  std::int32_t spline_seed{};
  SplineSingleCopyPosition spline_single_copy_position{SplineSingleCopyPosition::middle};
  friend bool operator==(const EffectorIntent&, const EffectorIntent&) = default;
};

inline constexpr std::uint32_t kMaxFieldIndexModulo = 1'000'000;
// What an Index Field counts: evaluated members (letters, curves, clones) or the
// iterations of the nearest enclosing Repeat (a single member outside Repeat).
enum class IndexFieldPopulation : std::uint8_t { element, repeat_iteration };
inline std::string_view index_field_population_name(IndexFieldPopulation value) noexcept {
  return value == IndexFieldPopulation::element ? "element"
       : value == IndexFieldPopulation::repeat_iteration ? "repeat-iteration" : "";
}
inline std::optional<IndexFieldPopulation> parse_index_field_population(std::string_view name) noexcept {
  if (name == "element") return IndexFieldPopulation::element;
  if (name == "repeat-iteration") return IndexFieldPopulation::repeat_iteration;
  return std::nullopt;
}

struct FieldIntent final : SoundObjectIntent {
  AutomataResponseSettings automata;
  ColorRangeFieldSettings color_range;
  FieldIntent() : SoundObjectIntent("Linear Field") {}
  FieldKind kind{FieldKind::linear};
  Point size{200.0, 200.0};
  double depth{200.0}; // Local Z extent of Ellipse and Rectangle when read in 3D.
  bool invert{};
  bool index_single_full{};
  std::uint32_t index_modulo{}; // Zero uses the full population; otherwise repeat every N members.
  IndexFieldPopulation index_population{IndexFieldPopulation::element};
  TimeFieldSettings time;
  PopulationFieldSettings population;
  std::optional<Uuid> point_reference;
  std::vector<FieldAssignment> fields; // Per-parameter inputs for Time; retained when Type is keyed.
  std::vector<SplineProfilePoint> remap;

  // Sample the placed image in its world frame, independent of Field placement.
  std::optional<Uuid> image_reference;
  ImageFieldChannel image_channel{ImageFieldChannel::alpha};
  // Optical Flow Field: movement of the referenced video's pixels.
  OpticalFlowFieldSettings optical_flow;
  OpticalFlowAnalysisSettings optical_flow_analysis;
  std::string depth_ai_model{kDefaultDepthAiModel};
  // Object Field: sampled objects in authored order (structural; unresolved IDs are
  // retained for undo or retargeting) and their animatable settings.
  std::vector<Uuid> object_sources;
  ObjectFieldSettings object;
  // Curvature Field: analysed source regions and proximity occluders, each an explicit
  // root list whose evaluated subtrees contribute (structural, like Object Field).
  std::vector<Uuid> curvature_sources;
  std::vector<Uuid> curvature_occluders;
  CurvatureSettings curvature;
  // Growth Field: the artwork the front travels through, where it starts (empty: the
  // Field's own position) and paths that join separate shapes (structural root lists).
  std::vector<Uuid> growth_sources;
  std::vector<Uuid> growth_seeds;
  std::vector<Uuid> growth_bridges;
  GrowthFieldSettings growth;
  // Data Source Field: the source, column and row settings each clone reads (data_source_field.hpp).
  DataSourceFieldSettings data_source;

  // Path Field.
  std::optional<Uuid> path_reference;
  double path_radius{50.0};
  double path_start{};
  double path_end{1.0};
  double path_offset{};
  // Closed: the source, with open contours closed, reads 100% inside; off, only the curve contributes.
  bool path_closed{true};
  std::vector<SplineProfilePoint> path_along_remap;
  // What the Field reads from the nearest curve point (path_field_settings.hpp).
  PathFieldData path_data;

  // Noise and Random Fields.
  ScalarNoiseSettings noise;
  std::int32_t random_seed{};
  // Selection Set Field: name-pattern rows, as a modifier's Input tab (modifier_input.hpp);
  // Unselected and Contour Match do not apply.
  ModifierInput input;

  // Paint Field: painted values on a hidden Field-local quadtree, retained when Type is keyed.
  PaintFieldGrid paint_grid;
  double paint_blur{}; // Field-local sampling softness.
  friend bool operator==(const FieldIntent&, const FieldIntent&) = default;
};

[[nodiscard]] std::string_view effector_aim_axis_name(EffectorAimAxis value) noexcept;
[[nodiscard]] std::optional<EffectorAimAxis> parse_effector_aim_axis(std::string_view value) noexcept;
[[nodiscard]] std::string_view spline_effector_orientation_name(SplineEffectorOrientation value) noexcept;
[[nodiscard]] std::optional<SplineEffectorOrientation> parse_spline_effector_orientation(std::string_view value) noexcept;
[[nodiscard]] std::string_view spline_single_copy_name(SplineSingleCopyPosition value) noexcept;
[[nodiscard]] std::optional<SplineSingleCopyPosition> parse_spline_single_copy(std::string_view value) noexcept;
[[nodiscard]] std::string_view effector_kind_name(EffectorKind kind) noexcept;
[[nodiscard]] std::optional<EffectorKind> parse_effector_kind(std::string_view value) noexcept;
[[nodiscard]] std::string_view text_effector_grouping_name(TextEffectorGrouping value) noexcept;
[[nodiscard]] std::optional<TextEffectorGrouping> parse_text_effector_grouping(std::string_view value) noexcept;
[[nodiscard]] std::string_view generated_member_transform_space_name(GeneratedMemberTransformSpace value) noexcept;
[[nodiscard]] std::optional<GeneratedMemberTransformSpace> parse_generated_member_transform_space(std::string_view value) noexcept;
[[nodiscard]] std::string_view generated_member_anchor_name(GeneratedMemberAnchor value) noexcept;
[[nodiscard]] std::optional<GeneratedMemberAnchor> parse_generated_member_anchor(std::string_view value) noexcept;
[[nodiscard]] std::string_view field_kind_name(FieldKind kind) noexcept;
[[nodiscard]] std::optional<FieldKind> parse_field_kind(std::string_view value) noexcept;
[[nodiscard]] std::string_view field_blend_mode_name(FieldBlendMode mode) noexcept;
[[nodiscard]] std::optional<FieldBlendMode> parse_field_blend_mode(std::string_view value) noexcept;
[[nodiscard]] bool field_assignment_affects(
    const FieldAssignment& assignment, std::string_view property) noexcept;
[[nodiscard]] bool valid_effector_intent(const EffectorIntent& intent) noexcept;
[[nodiscard]] bool valid_field_intent(const FieldIntent& intent) noexcept;

}  // namespace vecto::core
