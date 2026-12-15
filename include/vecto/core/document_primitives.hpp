#pragma once

#include "vecto/core/blend_mode.hpp"
#include "vecto/core/animation_value.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/clip_intent.hpp"
#include "vecto/core/compositing_precision.hpp"
#include "vecto/core/geometry_output_intent.hpp"
#include "vecto/core/graph_data_cell.hpp"
#include "vecto/core/graph_texture_source.hpp"
#include "vecto/core/layout_intent.hpp"
#include "vecto/core/camera_intent.hpp"
#include "vecto/core/copy_on_write.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/noise.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

struct NodeId final {
  std::uint64_t value{};
  friend constexpr bool operator==(NodeId, NodeId) = default;
};

struct NodeIntent final {
  NodeId id;
  std::string name;
  std::optional<NodeId> parent;
  friend bool operator==(const NodeIntent&, const NodeIntent&) = default;
};

struct TransformPrefix final {
  Uuid id;
  Point position{};
  double rotation{};
  Point scale{1.0, 1.0};
  Point origin{};
  std::optional<std::array<double, 6>> affine;
  std::optional<std::array<double, 6>> animation_space{};
  friend bool operator==(const TransformPrefix&, const TransformPrefix&) = default;
};

struct TransformIntent final {
  Point position{};
  double rotation{};
  Point scale{1.0, 1.0};
  Point origin{};
  // Exact local affine used when nested TRS composition introduces shear.
  // Parameter edits may replace it with a new TRS intent.
  std::optional<std::array<double, 6>> affine{};
  // Authored input-space compensation, applied outside TRS/affine and animation.
  // Unlike affine, sampling a transform channel must never clear this prefix.
  std::optional<std::array<double, 6>> animation_space{};
  // Ordered child-owned mappings between animation_space and this local TRS.
  std::vector<TransformPrefix> prefixes{};
  SpatialTransformIntent spatial{};
  friend bool operator==(const TransformIntent&, const TransformIntent&) = default;
};

enum class NodeKind : std::uint8_t {
  text, group, instance, bend, boolean_compound,
  // Primitive kinds, in PrimitiveKind order (rectangle first).
  rectangle, circle, arc, pie, star, polygon, donut, line, arrow, capsule, cross,
  spiral, gear, trapezoid, parallelogram, speech_bubble, heart, cloud, crescent,
  teardrop, tetromino, rose, maurer_rose, lissajous, hypocycloid, fractal_curve, pattern_grid, qr_code, barcode,
  grid, parametric_3d, background, material, path, generate_modifier, effector, field, blend, point_cloud,
  physics_constraint, image, physics_force, point_generator, layout, paint_layer, mask,
  spline_3d
};
enum class Visibility : std::uint8_t { inherit, on, off };
enum class LockScope : std::uint8_t {
  none = 0,
  selection = 1,
  transform = 2,
  hierarchy = 4,
  full_branch = 8,
  // Protect Alpha on a Paint Layer or Drawing Layer: painting keeps each pixel's
  // transparency. Not an edit lock; it never blocks selection, moves or edits.
  alpha = 16,
};

// The scopes that lock editing (everything but Protect Alpha).
inline constexpr std::uint8_t kEditLockBits = 15;

struct LockScopes final {
  std::uint8_t bits{};
  [[nodiscard]] bool contains(LockScope scope) const noexcept;
  // Any edit lock is set; Protect Alpha alone does not count.
  [[nodiscard]] bool edit_locked() const noexcept { return (bits & kEditLockBits) != 0; }
  [[nodiscard]] bool protects_alpha() const noexcept { return (bits & static_cast<std::uint8_t>(LockScope::alpha)) != 0; }
  void set(LockScope scope, bool enabled) noexcept;
  friend bool operator==(LockScopes, LockScopes) = default;
};

// Declared opaquely: the kinds are in property_graph_node_kind.hpp, included only where a kind is
// named, so a new kind does not rebuild every file that includes document.hpp.
enum class PropertyGraphNodeKind : std::uint8_t;

// Empty child names denote an explicit Parent step. Named steps always select a
// unique direct child; neither hierarchy order nor current selection is a locator.
struct GraphObjectReference final {
  bool absolute{};
  Uuid target;
  std::vector<std::string> path;
  friend bool operator==(const GraphObjectReference&, const GraphObjectReference&) = default;
};

enum class GraphSocketType : std::uint8_t { number, integer, boolean, string, vector2, color, geometry, field, enumeration, vector3, particles, prototypes, image };
struct GraphSocketDefinition final {
  Uuid id;
  std::string name{"Value"};
  GraphSocketType type{GraphSocketType::number};
  AnimationValue initial{0.0};
  double initial_y{};
  double minimum{-100000}, maximum{100000};
  std::string description, unit, choices; // Enum choices separated by '|'. Schema, not sampled state.
  double initial_z{};
  friend bool operator==(const GraphSocketDefinition&, const GraphSocketDefinition&) = default;
};
struct GraphSocketValue final {
  Uuid socket;
  AnimationValue value{0.0};
  double y{}; // Vector X uses value; each component has its own animation address.
  double z{};
  friend bool operator==(const GraphSocketValue&, const GraphSocketValue&) = default;
};

enum class GraphNoiseOutput : std::uint8_t { scalar, vector2, vector3 };

struct FieldAssignment;

// A graph Primitive node's Fields list (graph_node_fields.hpp, MAT-012b): one source layer per
// Field wired into its Field sockets. Shared by document copies until one writes it; compared
// out of line, where FieldAssignment is complete.
class GraphFieldLayerList final : public detail::CowValue<std::vector<FieldAssignment>> {
 public:
  using CowValue::CowValue;
  using CowValue::operator=;
  friend bool operator==(const GraphFieldLayerList&, const GraphFieldLayerList&);
};

// How the ramp arrives at a stop from the previous stop (the section before it).
// Sharp holds the previous color up to this stop: a hard edge at the stop.
enum class GradientStopInterpolation : std::uint8_t { linear, smooth, ease_in, ease_out, sharp };
inline constexpr double kGradientMidpointMinimum = 0.05;
inline constexpr double kGradientMidpointMaximum = 0.95;

struct GradientStop final {
  Uuid id;
  double offset{};
  Color color{};
  GradientStopInterpolation interpolation{GradientStopInterpolation::linear};
  // Fraction of the section before this stop where its blend curve is centered:
  // the 50 % color for Linear and Smooth.
  double midpoint{0.5};
  friend bool operator==(const GradientStop&, const GradientStop&) = default;
};

// Procedural Noise in a Material graph (shader-graph.md 5.4): the 3D Mapping applied to the
// sample point before Frequency, in place of the 2D Offset/Rotation/Scale of the noise
// settings. Offset in noise units, Rotation in degrees about X, then Y, then Z, Scale as a
// factor (1 = unchanged), so another Noise's output can drive it directly. Node-local; every
// other noise owner keeps its 2D mapping.
inline constexpr double kGraphNoiseTransformLimit = 1000000.0;
inline constexpr double kGraphNoiseScaleMinimum = 0.01;
inline constexpr double kGraphNoiseScaleMaximum = 100.0;
struct GraphNoiseTransform final {
  std::array<double, 3> offset{};
  std::array<double, 3> rotation{};
  std::array<double, 3> scale{1.0, 1.0, 1.0};
  friend bool operator==(const GraphNoiseTransform&, const GraphNoiseTransform&) = default;
};

struct PropertyGraphNode final {
  Uuid id;
  std::string name; // Optional editor label; local to this node, including instances.
  Uuid settings_source; // Same-graph linked settings; wiring and placement remain local.
  Uuid group_definition;
  Uuid loop_partner; // Explicit paired boundary; never an ordinary back-edge.
  std::vector<GraphSocketValue> group_values; // Stable socket identities, independent of interface order.
  std::optional<GraphSocketDefinition> value_socket; // Standalone typed default after ungrouping.
  PropertyGraphNodeKind kind{};  // number, the first kind
  Point position{}; // Editor space, never document/world coordinates.
  double number{};
  std::int64_t integer{};
  std::array<bool, 3> boolean_values{};
  // Object Properties · Geometry (Read): the geometry draws with its source object's fills and
  // strokes (Source Look) instead of the graph owner's. Kept through Read / Write changes.
  bool source_look{true};
  std::array<std::string, 5> string_values{}; // Literal or unconnected UTF-8 input defaults.
  GeometryOutput enum_value{GeometryOutput::curves};
  ScalarNoiseSettings noise;
  GraphNoiseOutput noise_output{GraphNoiseOutput::scalar};
  // Noise output range: -1..1 by default, 0..1 (value * 0.5 + 0.5) when normalized.
  bool noise_normalize{false};
  GraphNoiseTransform noise_transform; // Material graphs only; dormant elsewhere.
  // Native adapter type and typed authored defaults, in property-schema order.
  // Ordered geometry inputs precede these properties in input_properties/inputs.
  std::string native_type;
  std::vector<AnimationValue> native_values;
  std::array<std::vector<SplineProfilePoint>, 3> trim_profiles; // Count, Length, Speed; stable authored point IDs.
  std::vector<SplineProfilePoint> shape_profile; // Blend Shape; stable authored point IDs.
  std::array<std::vector<SplineProfilePoint>, 5> field_profiles; // Remap, Path Along, Sound Envelope/Response, Noise.
  std::array<double, 5> input_values{0, 1, 1, 0, 1};
  std::array<Point, 3> vector_values{}; // Vector Math defaults; dormant ports retain intent.
  // Local input indices retain their identities when a referenced object changes.
  std::vector<std::optional<Uuid>> inputs = std::vector<std::optional<Uuid>>(5);
  // Empty output names denote an ordinary single-output node. Property reads use
  // stable property socket IDs, independent of row order and collapsed groups.
  std::vector<std::string> input_outputs;
  std::vector<std::string> input_properties; // Write Property destinations, parallel to inputs.
  GraphObjectReference reference;
  // Tag property nodes: one FX filter, constraint tag or physics tag of the target
  // (graph_property_scope); empty lists the object's own properties.
  std::string scope;
  // A Primitive node's Fields list; its source layers name the nodes wired into its Field
  // sockets ("field:<property>" entries after its settings). Unset for other nodes.
  GraphFieldLayerList field_layers;
  // "Show Settings on Card" (procedural-materials.md MAT-010c): this card shows its setting rows
  // while the Node settings preference is In Attributes. Display state local to the node, like
  // its name (instances keep their own); saved, never animated.
  bool settings_on_card{};
  // Gradient Ramp (Material graphs, shader-graph.md 10.3): stops with stable ids, in any
  // order; the ramp sorts them by offset. Empty for every other kind.
  std::vector<GradientStop> gradient_stops;
  // Image Texture and Canvas Texture (Material graphs, shader-graph.md 5.5): the source read.
  // Set by a command, never keyed; none for every other kind.
  GraphTextureSource texture_source;
  // Data Table (data-sources.md 8.4): the source, Column and Key Column. Text to Choice: its
  // choice family. Set by a command, never keyed; empty for every other kind.
  GraphDataCell data_cell;
  std::vector<GraphChoice> choices;
  friend bool operator==(const PropertyGraphNode&, const PropertyGraphNode&) = default;
};

// A node group of an FX Graph (fx_graph_groups.hpp): authored organization only. The
// graph stays flat; a group lists its direct member nodes and names its boundary sockets.
struct FxGroupSocket final {
  Uuid node;           // the flat output this boundary socket stands for
  std::string socket;  // that output's socket id; empty for a node's single output
  std::string name;    // empty uses the default name
  friend bool operator==(const FxGroupSocket&, const FxGroupSocket&) = default;
};
struct FxNodeGroup final {
  Uuid id;
  Uuid parent;  // the enclosing group; empty at the graph's top level
  std::string name{"Node Group"};
  Point position, input_position, output_position;  // card, Group Input and Group Output
  std::vector<Uuid> nodes;                           // direct members
  std::vector<FxGroupSocket> inputs, outputs;        // interface order and names
  friend bool operator==(const FxNodeGroup&, const FxNodeGroup&) = default;
};

struct EffectEntry;

// An object graph's FX node members (graph_effects.hpp), shared by document copies until
// one writes them. Compared out of line, where EffectEntry is complete.
class GraphEffectList final : public detail::CowValue<std::vector<EffectEntry>> {
 public:
  using CowValue::CowValue;
  using CowValue::operator=;
  friend bool operator==(const GraphEffectList&, const GraphEffectList&);
};

struct NodeGraphTag final {
  Uuid id;
  std::string name{"Node Graph"};
  bool enabled{true};
  std::vector<PropertyGraphNode> nodes;
  std::vector<GraphSocketDefinition> group_inputs, group_outputs;
  std::string preset; // Built-in Node FX preset identity; empty for user-built graphs/definitions.
  // Linked graph instance: nodes, settings and animation come from the source tag;
  // owner-relative references resolve against this tag's owner. Empty otherwise.
  Uuid instance_owner, instance_tag;
  std::vector<FxNodeGroup> fx_groups;  // An FX Graph's node groups; empty for other graphs.
  // An object graph's FX nodes (docs/features/procedural-materials.md, section 4.2): one
  // ordinary effect entry per FX or Merge node, with the node's id and `group` = this tag's
  // id. Their tracks are effect.<member>.<field> on the object carrying the tag. Unset for
  // FX Graphs, whose members stay in their Style's list.
  GraphEffectList effects;
  friend bool operator==(const NodeGraphTag&, const NodeGraphTag&) = default;
};

struct NodeGraphRef final {
  Uuid owner, tag;
  std::vector<Uuid> path{}; // Contextual group placements; empty for an attached graph/definition.
  friend bool operator==(const NodeGraphRef&, const NodeGraphRef&) = default;
};

// Geometry or value nodes of one graph selected in the Node Graphs editor; Attributes
// shows their settings (procedural-materials.md §6.4, MAT-010). `nodes` is in selection
// order, the first being the one whose settings are shown.
struct GraphNodeSelection final {
  NodeGraphRef graph;
  std::vector<Uuid> nodes;
  friend bool operator==(const GraphNodeSelection&, const GraphNodeSelection&) = default;
};

// Shared authoritative state for every object that can live in the Object
// Manager hierarchy. Concrete intents remain strongly typed without RTTI.
struct VectoObjectIntent {
  explicit VectoObjectIntent(std::string default_name = "Object")
      : name(std::move(default_name)) {}

  Uuid id;
  std::string name;
  std::optional<Uuid> parent;
  std::vector<Uuid> children;
  TransformIntent transform{};
  Visibility visibility{Visibility::inherit};
  LockScopes locks{};
  bool enabled{true};
  bool clip_children{};
  // Fill Reference: the Fill tool reads this branch's artwork as line-art
  // boundaries. Tool targeting state like locks; not animated.
  bool fill_reference{};
  // Guide: shown and editable on the canvas, left out of renders and exports
  // (Stage 12a reference artwork). A role flag like Fill Reference; not animated.
  bool guide{};
  IgnoreClip ignore_clip{IgnoreClip::off};
  // Precision of this branch's offscreen work; empty inherits the parent (the
  // document at the root). Structural, not animated.
  std::optional<CompositingPrecision> precision{};
  double opacity{1.0};
  BlendMode blend_mode{BlendMode::normal};
  // GAME-035: Draw Order inside a defined character: whole parts this object (with
  // everything inside it) draws in front of (positive) or behind (negative) its place.
  // Keyable, Step (character_draw_order.hpp).
  std::int32_t draw_order{};
  GeneratedSelectionOutputs selection_outputs;
  GeometryOutput geometry_output{GeometryOutput::curves};
  LayoutItemIntent layout_item;
  std::vector<NodeGraphTag> node_graphs;
  friend bool operator==(const VectoObjectIntent&,
                         const VectoObjectIntent&) = default;
};

struct FillIntent final {
  Uuid id{};
  Color color{76, 141, 255, 255};
  friend bool operator==(const FillIntent&, const FillIntent&) = default;
};

enum class StrokeCap : std::uint8_t { butt, round, square };

struct StrokeIntent final {
  Uuid id;
  Color color{0, 0, 0, 255};
  double width{4.0};
  StrokeCap cap{StrokeCap::round};
  friend bool operator==(const StrokeIntent&, const StrokeIntent&) = default;
};

enum class FieldBlendMode : std::uint8_t {
  add, subtract, multiply, divide, minimum, maximum,
  difference, exclude, replace, average, power
};

struct PathPressureKnot final {
  // Dimensionless normalized fitted-path arc length and normalized pressure.
  // Raw pointer samples never enter this authoritative profile.
  double position{};
  double pressure{1.0};
  double tilt_x{}, tilt_y{}; // normalized pen tilt, [-1,1]; zero for a mouse
  double velocity{}; // captured gesture-start screen px/s, independent of playback
  double roll{}; // pen barrel roll, [-1,1) of a half turn; zero without roll data
  friend bool operator==(const PathPressureKnot&,
                         const PathPressureKnot&) = default;
};

enum class ResizeAnchor : std::uint8_t {
  top_left,
  top_center,
  top_right,
  center_left,
  center,
  center_right,
  bottom_left,
  bottom_center,
  bottom_right,
};

}  // namespace vecto::core
