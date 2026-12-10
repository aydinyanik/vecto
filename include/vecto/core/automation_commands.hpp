#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/automation_state.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/artboard_seamless.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/hierarchy_animation.hpp"
#include "vecto/core/storyboard_shot.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace vecto::core {

class EditorCore;
class Document;

enum class RectangleStepKind { create, set, key };
struct RectangleStep final {
  RectangleStepKind kind{RectangleStepKind::create};
  std::string target;  // Create declares an alias; subsequent steps refer to it.
  std::string property;
  AnimationValue value{0.0};
  double frame{};
  AnimationInterpolation interpolation{AnimationInterpolation::linear};
};

enum class AutomationChange { applied, unchanged, refused };
struct RectangleStepResult final {
  AnimationPropertyAddress address;
  AutomationChange change{AutomationChange::applied};
  std::optional<TrackKeyRef> key;
  std::string reason{};
};

struct RectangleReceipt final {
  ActionResult result;
  bool committed{};
  std::string alias;
  Uuid created;
  std::vector<RectangleStepResult> steps;
  AutomationState state;
  std::vector<Uuid> selection;
};

// What replacing or closing a dirty document does with its unsaved edits. The API never
// discards silently and never shows the desktop's unsaved-changes prompt.
enum class UnsavedChoice { refuse, save, discard };
// save_as_folder: a new `.vectoproject` folder (Save As › Project folder); the document is its Project.vecto.
enum class DocumentPathUse { open, save_as, save_as_folder };
struct LifecycleRefusal final {
  std::string code, message;
};
inline constexpr std::size_t kDocumentPathBytes = 4096;

// Selection edits mirror the desktop gestures; the whole call refuses when any target does.
enum class SelectionEditKind { replace, add, toggle, clear, primary };
struct SelectionTargetRefusal final {
  std::string target, code;
};
struct SelectionReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<SelectionTargetRefusal> refused;
  // Recorded means the desktop appended its "Select Objects" step to the shared undo stack.
  bool changed{}, history_recorded{};
  AutomationState state;
  std::vector<Uuid> selection;
  std::optional<Uuid> primary;
};
// Bounded so a full request (36-byte ids) stays within the 16 KiB operation limit.
inline constexpr std::size_t kSelectionTargets = 256;

// API-004 property discovery and edits over explicit, existing targets. Bounded so a full
// request stays within the 16 KiB operation limit and a description within the response cap.
inline constexpr std::size_t kPropertyTargets = 64, kPropertyEdits = 16, kPropertyDescriptions = 256,
                             kPropertyNames = 64;
struct PropertyDefinition;
struct PropertyTargetState final {
  Uuid owner;
  bool applicable{}, keyed{}, track_enabled{true};
  std::optional<AnimationValue> base, sampled;  // authored base intent; latest evaluated frame (or the asked frame)
  // SDK-2a: with TransformSpace::world, a transform channel's sampled value in document-world space: positions map
  // through the space the position channels live in (as world edits do); rotation/scale decompose the world matrix.
  std::optional<AnimationValue> world;
};
struct PropertyDescription final {
  const PropertyDefinition* definition{};
  std::string label;
  std::size_t eligible{}, keyed{};
  bool partial{}, animatable{}, mixed{};
  std::optional<AnimationValue> common;  // sampled value shared by every eligible target
  std::vector<PropertyTargetState> targets; std::string address;  // Concrete identity-bearing address, including named tag mappings.
};
struct PropertyTargetRefusal final {
  std::string target, property, code;
};
struct PropertyDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PropertyDescription> properties;
  bool truncated{};
  AutomationState state;
};
// Inspector multi-edit semantics: when the inspector lists a property for partial selections
// (`skip`, the default) targets lacking it are skipped and reported; otherwise, or with
// `refuse`, a target lacking it refuses the whole call.
enum class InapplicableTargets { skip, refuse };
enum class TransformSpace { local, world };
struct AutomationPropertyEdit final {
  std::string property;
  PropertyValue value{0.0};
  PropertyEditMode mode{PropertyEditMode::absolute};
  bool reset{};
};
struct PropertyEditRequest final {
  std::vector<std::string> targets;
  std::vector<AutomationPropertyEdit> edits;
  // Keys at this frame without moving the playhead; absent edits at the current frame
  // exactly as the inspector does (Auto Key, keyed tracks, base edits).
  std::optional<double> frame;
  AnimationInterpolation interpolation{AnimationInterpolation::linear};
  InapplicableTargets inapplicable{InapplicableTargets::skip};
  // World space maps transform.position.x/y through each target's parent-world matrix.
  TransformSpace space{TransformSpace::local};
};
struct PropertyEditResult final {
  Uuid owner;
  std::string property;
  AutomationChange change{AutomationChange::applied};
  bool skipped{};
  std::optional<AnimationValue> base_before, base_after;
  std::optional<TrackKeyRef> key;
};
struct PropertyEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PropertyEditResult> results;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
// Align, distribute and the selection transforms (mirror, rotate 90) over explicit targets,
// through the desktop's AlignmentCommands transaction.
enum class ArrangeKind { align, distribute, transform };
struct ArrangeRequest final {
  std::vector<std::string> targets;
  ArrangeKind kind{ArrangeKind::align};
  AlignmentEdge edge{AlignmentEdge::left};
  AlignmentReference reference{AlignmentReference::selection};
  DistributionKind distribution{DistributionKind::horizontal_centers};
  SelectionTransformOperation operation{SelectionTransformOperation::mirror_horizontal};
};
struct ArrangeReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};

// API-005 object editing over explicit targets through the desktop's HierarchyCommands.
inline constexpr std::size_t kObjectTargets = 256, kObjectNameBytes = 256, kDuplicateMapping = 96;
enum class ObjectEditKind { rename, duplicate, remove, enabled, visibility, locks, instance };
struct ObjectEditRequest final {
  ObjectEditKind kind{ObjectEditKind::rename};
  std::vector<std::string> targets;
  std::string name;
  bool enabled{true};
  Visibility visibility{Visibility::inherit};
  LockScopes lock_mask, locks;  // locks: the scopes in lock_mask take their bit in locks
  // Enabled/visibility: key at this frame (Step) without moving the playhead; absent edits
  // at the current frame as the Object Manager does (Auto Key, keyed tracks, base edits).
  std::optional<double> frame;
};
struct ObjectEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> changed;                       // targets whose state changed
  std::vector<std::pair<Uuid, Uuid>> duplicated;   // source -> copy: roots first, then descendants
  std::vector<Uuid> created;                       // duplicated roots or new linked Instances
  bool committed{}, history_recorded{}, mapping_truncated{};
  std::string label;
  AutomationState state;
};
// Artboards through the desktop's ArtboardCommands (one undo step; activation records none).
inline constexpr std::size_t kArtboardNameBytes = 256;
inline constexpr double kArtboardMaximumSize = 1.0e6;
// Placement and storyboard kinds (Stage 12b): place (an Artboard Instance of `source` on the target at
// `parent`/`index`), add_shots (`sources` at shot position `index`), new_shot (a new "Shot N" artboard as a
// shot at `index`), reorder_shots (every shot of the target once, in `shots` order) and shot (one shot's
// `length` and/or `notes`; a length ripples later shots). `index` kArtboardIndexEnd appends.
enum class ArtboardEditKind {
  create, duplicate, activate, rename, resize, reorder, remove, background, fit,
  place, add_shots, new_shot, reorder_shots, shot,
  columns, move  // the artboard grid (artboard_grid.hpp); neither names a target
};
inline constexpr std::size_t kArtboardIndexEnd = static_cast<std::size_t>(-1);
inline constexpr std::size_t kStoryboardShots = 256;  // add_shots/reorder_shots IDs and described shots
inline constexpr double kShotMaximumSeconds = 1.0e6;
struct ArtboardEditRequest final {
  ArtboardEditKind kind{ArtboardEditKind::create};
  std::string target;
  std::string name;
  double width{}, height{};
  ResizeAnchor anchor{ResizeAnchor::center};
  std::size_t index{};
  std::optional<bool> transparent;
  std::optional<ArtboardSeamless> seamless;  // page: one page setting per call (one undo step)
  std::vector<std::string> objects;  // fit: objects on the target; empty fits everything it shows
  std::string source;                // place: the placed artboard
  std::string parent;                // place: a node on the target; empty places at the artboard root
  std::vector<std::string> sources;  // add_shots: the artboards to add as shots
  std::vector<std::string> shots;    // reorder_shots: the new order; shot: the one shot edited
  // shot: any combination, one undo step through ArtboardCommands::edit_shot.
  std::optional<std::string> shot_name;
  std::optional<std::string> action, dialogue;  // at most kMaximumShotText bytes each
  std::optional<std::string> voice;             // a voice id (storyboard_voice.hpp) or empty for none
  // Detail groups named in the call: a choice value (choice index + 1) or 0 to clear.
  std::vector<std::pair<ShotDetail, std::uint8_t>> details;
  std::optional<double> start;   // seconds; rolls the cut with the shot before
  std::optional<double> length;  // seconds (ripple)
  std::int32_t columns{};            // columns: artboards per grid row
  std::vector<std::string> artboards;  // move: the artboards moved to grid position `index`
};
struct ArtboardEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  Uuid artboard;  // the created, duplicated or edited artboard (new_shot: the new shot's artboard)
  std::vector<Uuid> created;  // place, add_shots, new_shot: the new Artboard Instances in shot order
  bool committed{}, changed{}, history_recorded{};
  std::string label;
  AutomationState state;
};

// API-006 creation and hierarchy over explicit references through the desktop's
// CreationCommands and HierarchyCommands::move_hierarchy (docs/workflows/modifier-key-creation.md).
inline constexpr std::size_t kCreationReferences = 256, kHierarchyTargets = 256, kPlacementReceipt = 64;
struct CreationCatalogEntry final {
  std::string id, label, family;
  bool wraps_by_default{};                  // selection-aware creation with references wraps them
  std::vector<std::string_view> properties;  // shared-catalog parameter properties (shapes)
};
struct NotCreatable final { std::string_view id, reason; };
struct CreateRequest final {
  std::string kind;  // a creation_catalog() id
  CreationMode mode{CreationMode::selection_aware};
  std::vector<std::string> references;  // never the live selection
  std::optional<std::string> primary;
  HierarchyAnimationMode animation{HierarchyAnimationMode::preserve_current};
};
struct HierarchyPlacement final {
  Uuid id, artboard;
  std::optional<Uuid> parent;
  std::size_t index{};
};
struct HierarchyMoveRequest final {
  std::vector<std::string> targets;
  // Destination: before/after a sibling reference, else parent (or an artboard root) at index
  // (the destination's current child slot, as an Object Manager drop; absent = last).
  std::optional<std::string> before, after, parent, artboard;
  std::optional<std::size_t> index;
  HierarchyAnimationMode animation{HierarchyAnimationMode::preserve_current};
};
struct HierarchyReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  CreationMode resolved{CreationMode::normal};
  std::vector<Uuid> created;
  std::vector<HierarchyPlacement> placements;  // created nodes, then the references/targets
  bool committed{}, history_recorded{}, animation_affected{};
  std::string label;
  AutomationState state;
};

// API-007 references over explicit targets: the shared catalog's reference-typed properties
// (the inspector pickers), an Instance's source and its INSTANCE-002 overrides.
inline constexpr std::size_t kReferenceTargets = 64, kReferenceProperties = 64, kReferenceOverrides = 256,
                             kReferenceOverridable = 512;
struct ReferencePropertyState final {
  std::string_view property, label, accepts;  // accepts: the property's validation rule token
  bool required{}, animatable{}, keyed{}, track_enabled{true};
  std::optional<Uuid> base, sampled;          // authored base intent; latest evaluated frame
};
struct InstanceOverrideState final {
  std::string property;
  std::optional<Uuid> target;  // nullopt while the override is dormant
  bool active{};
};
struct InstanceReferenceState final {
  Uuid source;
  bool keyed_source{}, overrides_truncated{}, overridable_truncated{};
  std::size_t override_count{}, inactive_count{};
  std::vector<InstanceOverrideState> overrides;
  std::vector<std::string> overridable;  // properties of the source a Localize may override
  std::string make_master;               // empty when available, else the desktop's blocking reason
};
struct ReferenceTargetDescription final {
  Uuid owner;
  std::vector<ReferencePropertyState> references;
  std::optional<InstanceReferenceState> instance;
};
struct ReferenceDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<ReferenceTargetDescription> targets;
  AutomationState state;
};
enum class ReferenceEditKind { set, make_master, localize, unlocalize, reset_overrides, clear_inactive };
struct ReferenceEditRequest final {
  ReferenceEditKind kind{ReferenceEditKind::set};
  std::vector<std::string> targets;
  std::string property;                 // set: a reference property or instance.source
  std::optional<std::string> source;    // set: absent clears an optional reference
  std::vector<std::string> properties;  // localize (required) / unlocalize (empty = every field)
  std::optional<double> frame;          // set: a Step key at this frame, playhead unmoved
};
struct ReferenceEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> changed;
  std::optional<Uuid> master;  // make_master: the new editable master (the old source becomes an Instance)
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
// The shared catalog's reference-typed properties, in catalog order.
[[nodiscard]] std::span<const std::string_view> reference_catalog_properties();

// API-008 generators over explicit targets: the generator kinds outside the API-006 catalog,
// a describe of inputs/output, and the Convert menu, Point Generator and Layout commands.
inline constexpr std::size_t kGeneratorTargets = 64, kGeneratorChildren = 256;
struct GeneratorReferenceInput final {
  std::string_view property, label;
  Uuid source;
};
struct GeneratorDescription final {
  Uuid id;
  std::string kind;  // empty for an ordinary object
  std::optional<std::string> mode;
  bool enabled{}, releasable{}, editable_point_cloud{}, layout_item{}, children_truncated{};
  std::string collapse;  // empty when Collapse applies, else the desktop's reason
  std::size_t child_count{};
  std::vector<Uuid> children;  // nested inputs in order (first kGeneratorChildren)
  // Nested Fields and Effectors configure the generator rather than feed it (configures_modifier); they are
  // never inputs (first kGeneratorChildren each).
  std::vector<Uuid> nested_effectors, nested_fields;
  std::vector<GeneratorReferenceInput> references;
  std::optional<LayoutIntent> layout;
};
struct GeneratorDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<GeneratorDescription> targets;
  AutomationState state;
};
// What a target's branch draws in a published scene (rule 5: the target and its descendants).
struct GeneratorOutput final {
  std::size_t items{};
  std::optional<Rect> bounds;
  std::optional<std::size_t> points;
  std::optional<std::string> warning;
};
enum class GeneratorEditKind {
  collapse, release, editable_point_cloud, layout_fit, add_variant, duplicate_variant, rename_variant, remove_variant
};
struct GeneratorEditRequest final {
  GeneratorEditKind kind{GeneratorEditKind::collapse};
  std::vector<std::string> targets;
  bool preserve_animation{true};  // release
  std::string variant, name;      // Layout variant edits
};
struct GeneratorEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created, selection;
  std::string variant;  // add/duplicate: the new variant's ID
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
struct EvaluatedScene;
// API-009 deformers (automation_deformers.hpp).
struct DeformerDescribeResult;
struct DeformerEditRequest;
struct DeformerEditReceipt;
// API-010 Fields and Effectors (automation_fields.hpp).
struct FieldDescribeResult;
struct FieldEditRequest;
struct FieldEditReceipt;
// API-011 paths (automation_paths.hpp).
struct PathDescribeResult;
struct PathRegionsResult;
struct PathEditRequest;
struct PathEditReceipt;
enum class PathSpace;
// API-012 strokes and brushes (automation_strokes.hpp).
struct StrokeCatalogEntry;
struct StrokeDescribeResult;
struct StrokeEditRequest;
struct StrokeEditReceipt;
// API-013 text and typography (automation_text.hpp).
struct TextFontsResult;
struct TextDescribeResult;
struct TextEditRequest;
struct TextEditReceipt;
// API-014 appearance entries (automation_appearance.hpp).
struct AppearanceDescribeResult;
struct AppearanceEditRequest;
struct AppearanceEditReceipt;
// API-015 Style tags and FX stacks (automation_effects.hpp).
struct StyleDescribeResult;
struct EffectEditRequest;
struct EffectEditReceipt;
struct EffectRef;
struct FxBakePlan;
// FXG-1 FX Graph nodes and wiring (automation_fx_graph.hpp).
struct FxGraphDescription;
struct FxGraphEditRequest;
// LF-1 Lens Flare FX elements and looks (automation_lens_flare.hpp).
struct LensFlareDescribeResult;
struct LensFlareEditRequest;
// API-016 timeline, keys and tracks (automation_timeline.hpp).
struct TimelineStatus;
struct TimelineDescribeResult;
struct TimelineEditRequest;
struct TimelineEditReceipt;
// API-017 output settings and delivery planning (automation_output.hpp).
struct OutputDescribeResult;
struct OutputEditRequest;
struct OutputEditReceipt;
struct OutputExportRequest;
struct OutputExportPlan;
// API-018 images and media (automation_media.hpp).
struct ImageIntent;
struct MediaPlaceRequest;
struct MediaEditRequest;
struct MediaPlan;
struct MediaEditReceipt;
struct MediaDescribeResult;
struct AlembicReferenceIntent;  // API-035
// API-019 swatches and the asset library (automation_libraries.hpp).
struct SwatchDescribeResult;
struct MaterialDescribeResult;
struct SwatchEditRequest;
struct SwatchEditReceipt;
struct LibrarySaveRequest;
struct LibraryInputAssignment;
struct LibrarySavePlan;
struct LibraryReceipt;
class AssetLibraryEdit;
// API-020 node graphs (automation_graphs.hpp).
struct GraphDescribeResult;
struct GraphRefSpec;
struct GraphEditRequest;
struct GraphEditReceipt;
// API-021 paint, fill and masks (automation_paint.hpp).
struct PaintDescribeResult;
struct PaintEditRequest;
struct PaintEditReceipt;
struct PaintSampler;
struct ContentFillRequest;
struct ContentFillPlan;
struct ContentFillTiles;
struct MaskEditRequest;
// API-022 Drawing Layers (automation_drawings.hpp).
struct DrawingDescribeResult;
struct DrawingEditRequest;
struct DrawingEditReceipt;
// API-023 procedural motion (automation_motion.hpp).
struct MotionEditRequest;
struct MotionEditReceipt;
// API-024 editorial (automation_editorial.hpp).
struct EditorialDescribeResult;
struct EditorialEditRequest;
struct EditorialEditReceipt;
// API-025 spatial (automation_spatial.hpp).
struct SceneDescribeResult;
struct SceneEditRequest;
struct SceneEditReceipt;
// API-026 rigs and constraints (automation_constraints.hpp).
struct ConstraintDescribeResult;
struct ConstraintEditRequest;
struct RigDescribeResult;
struct RigEditRequest;
struct PointTagDescribeResult;
struct PointTagEditRequest;
// Character Definitions (automation_characters.hpp).
struct CharacterDescribeResult;
struct CharacterSuggestResult;
struct CharacterEditRequest;
struct CharacterEditReceipt;
struct RigSynonyms;
// Retarget Maps (automation_retarget.hpp).
struct RetargetMapDescribeRequest;
struct RetargetMapDescribeResult;
struct RetargetMapEditRequest;
struct RetargetMapEditReceipt;
// API-027 physics (automation_physics.hpp).
struct PhysicsDescribeResult;
struct PhysicsEditRequest;
struct PhysicsEditReceipt;
struct PhysicsBakeRequest;
struct PhysicsBakePlan;
struct PhysicsBakeResult;
// API-028 motion tracking (automation_tracking.hpp).
struct TrackingDescribeResult;
struct TrackingSamplesResult;
struct TrackingEditRequest;
struct TrackingEditReceipt;
struct TrackingRunRequest;
struct TrackingRunReceipt;
// API-045 camera solve, surfaces, masks, lens and scene (automation_tracking_solve.hpp).
struct TrackingSolveDescribeResult;
struct TrackingSolveEditRequest;
struct TrackingCameraRequest;
struct TrackingCalibrationRequest;
struct TrackingCalibrationStart;
struct TrackingCalibrationSnapshot;
class TrackingCalibrationRun;
// Point Cloud > Mesh: Gaussian Splat point selection, Delete Points and the Mesh job
// (automation_splat_points.hpp).
struct SplatPointsStatus;
struct SplatPointsRequest;
struct SplatPointsReceipt;
struct ParticleDescribeResult;
struct ParticleGradientRequest;
struct ParticleObjectsRequest;
struct ParticleEditReceipt;
// API-030 Audio FX (automation_audio.hpp).
struct AudioDescribeResult;
struct AudioEditRequest;
struct AudioEditReceipt;
// API-040 document color management (automation_color.hpp).
struct ColorDescribeResult;
struct ColorEditRequest;
struct ColorEditReceipt;
// API-043 Live Dimensions (automation_dimensions.hpp).
struct DimensionDescribeResult;
struct DimensionCreateRequest;
struct DimensionAttachRequest;
struct RigEditReceipt;
struct CustomProperty; struct CustomPropertyGroup;
// API-042 Bones, Setup Mode and poses (automation_bones.hpp).
struct BoneDescribeResult;
struct BoneEditRequest;
struct PoseDescribeResult;
struct PoseEditRequest;
struct BoneSessionFlags;
[[nodiscard]] GeneratorOutput generator_output(const Document& document, const EvaluatedScene& scene, const Uuid& id);

// Owned by Editor; borrows that editor for its entire lifetime. No transport dependencies.
class AutomationCommands final {
 public:
  explicit AutomationCommands(EditorCore& editor) noexcept : editor_(editor) {}
  [[nodiscard]] AutomationState state() const;
  [[nodiscard]] bool busy() const noexcept;
  [[nodiscard]] static std::span<const std::string_view> rectangle_properties() noexcept;
  [[nodiscard]] RectangleReceipt rectangle_batch(const AutomationState& expected,
                                                 std::span<const RectangleStep> steps);
  [[nodiscard]] ActionResult history(const AutomationState& expected, bool redo);
  // File lifecycle preconditions bind identity, restoration lineage, revision and history;
  // the frame, selection and Auto Key do not affect what a save writes or a close discards.
  [[nodiscard]] std::optional<LifecycleRefusal> lifecycle_precondition(const AutomationState& expected) const;
  [[nodiscard]] static std::optional<LifecycleRefusal> unsaved_precondition(bool dirty, bool has_path,
                                                                            UnsavedChoice choice);
  // Absolute, normalized, bounded .vecto paths; Save As over an existing file needs overwrite.
  // A project folder must be new, as on the desktop (overwrite does not apply).
  [[nodiscard]] static std::optional<LifecycleRefusal> validate_document_path(
      const std::filesystem::path& path, DocumentPathUse use, bool overwrite);
  // Applies one selection gesture through SessionCommands::set_selection/clear_selection.
  // Targets are resolved against existing nodes only (never interned); hidden or
  // selection-locked targets are refused as the canvas refuses them.
  [[nodiscard]] SelectionReceipt edit_selection(const AutomationState& expected, SelectionEditKind kind,
                                                std::span<const std::string> targets,
                                                const std::optional<std::string>& primary);
  // Shared-catalog descriptions of existing targets: applicability, ranges, mixed and keyed
  // state; per-target values only for explicitly named properties. Side-effect free. With `frame`
  // the sampled values are the authored tracks sampled at that frame (sampled_document_at_frame;
  // the evaluated frame itself at the playhead) without moving the playhead; `world` adds
  // world-space transform values (SDK-2a).
  [[nodiscard]] PropertyDescribeResult describe_properties(std::span<const std::string> targets,
                                                           std::span<const std::string> properties,
                                                           std::string_view prefix,
                                                           std::optional<double> frame = std::nullopt,
                                                           TransformSpace space = TransformSpace::local) const;
  // One undo step through PropertyCommands::set_target_properties (the inspector's command);
  // with `frame`, keys through Document::upsert_animation_key as the rectangle batch does.
  [[nodiscard]] PropertyEditReceipt edit_properties(const AutomationState& expected,
                                                    const PropertyEditRequest& request);
  [[nodiscard]] ArrangeReceipt arrange(const AutomationState& expected, const ArrangeRequest& request);
  // Rename/duplicate/delete/enabled/visibility/locks through HierarchyCommands' explicit-target
  // forms; a refused target refuses the whole call before any mutation.
  [[nodiscard]] ObjectEditReceipt edit_objects(const AutomationState& expected, const ObjectEditRequest& request);
  [[nodiscard]] ArtboardEditReceipt edit_artboard(const AutomationState& expected, const ArtboardEditRequest& request);
  [[nodiscard]] static std::span<const CreationCatalogEntry> creation_catalog();
  [[nodiscard]] static std::span<const NotCreatable> not_creatable() noexcept;
  // One undo step: the references become the creation context and the desktop command runs;
  // the created nodes replace the selection as on the desktop. Refusals change nothing.
  [[nodiscard]] HierarchyReceipt create(const AutomationState& expected, const CreateRequest& request);
  // SDK-2a create(Type, **values): `create` runs one creation flow above, then `values` edits the created nodes
  // through edit_properties (targets filled in, inapplicable refused); both merge into ONE undo step named after the
  // creation (AutomationCommandScope) and the created nodes stay selected. A refused edit rolls the creation back.
  [[nodiscard]] HierarchyReceipt create_with_values(
      const AutomationState& expected, const std::function<HierarchyReceipt(const AutomationState&)>& create,
      PropertyEditRequest values);
  [[nodiscard]] HierarchyReceipt move(const AutomationState& expected, const HierarchyMoveRequest& request);
  // Side-effect free: each target's reference properties and, for Instances, source and overrides.
  [[nodiscard]] ReferenceDescribeResult describe_references(std::span<const std::string> targets) const;
  // One undo step through the picker's PropertyCommands::set_target_properties or the Instance
  // inspector's HierarchyCommands commands; a refused target refuses the whole call first.
  [[nodiscard]] ReferenceEditReceipt edit_references(const AutomationState& expected, const ReferenceEditRequest& request);
  // API-008: the generator kinds outside creation_catalog(), created through the same flow as create().
  [[nodiscard]] static std::span<const CreationCatalogEntry> generator_catalog();
  [[nodiscard]] HierarchyReceipt create_generator(const AutomationState& expected, const CreateRequest& request);
  [[nodiscard]] GeneratorDescribeResult describe_generators(std::span<const std::string> targets) const;
  // One undo step through the desktop's Collapse, Release, Editable Point Cloud or Layout command;
  // the targets become its context and a refused target refuses the whole call first.
  [[nodiscard]] GeneratorEditReceipt edit_generators(const AutomationState& expected, const GeneratorEditRequest& request);
  // API-009: side-effect free scope/configuration of each target (automation_deformers.hpp).
  [[nodiscard]] DeformerDescribeResult describe_deformers(std::span<const std::string> targets) const;
  // One undo step through the desktop's Reset Affects, Grid Warp knot, Noise remap or Envelope
  // command; a refused target refuses the whole call first.
  [[nodiscard]] DeformerEditReceipt edit_deformers(const AutomationState& expected, const DeformerEditRequest& request);
  // API-010: a `field.<name>`/`effector.<name>` kind through create()'s flow and the desktop's
  // Field/Effector command; `attributes` are a new Field layer's targets (child mode).
  [[nodiscard]] HierarchyReceipt create_field(const AutomationState& expected, const CreateRequest& request,
                                              std::vector<std::string> attributes);
  // Side-effect free wiring of each target: role, profiles, users, Field layers, Effector list.
  [[nodiscard]] FieldDescribeResult describe_fields(std::span<const std::string> targets) const;
  // One undo step through the Fields tab, Field drop, Effector list or remap-curve command;
  // a refused target refuses the whole call first.
  [[nodiscard]] FieldEditReceipt edit_fields(const AutomationState& expected, const FieldEditRequest& request);
  // API-011: side-effect free contours/anchors of each target at the displayed pose, in `space`.
  [[nodiscard]] PathDescribeResult describe_paths(std::span<const std::string> targets, PathSpace space) const;
  // The Shape Builder plan of explicit sources against `scene` (the latest published frame).
  [[nodiscard]] PathRegionsResult shape_builder_regions(std::span<const std::string> sources,
                                                        const EvaluatedScene& scene) const;
  // One undo step through the Node/Pen tool's anchor commands, Convert/Merge/Split/Restore or the
  // Shape Builder commit; a refused target refuses the whole call first.
  [[nodiscard]] PathEditReceipt edit_paths(const AutomationState& expected, const PathEditRequest& request);
  // API-012: the built-in brush presets, and each target's pressure profile and Stroke brush settings.
  [[nodiscard]] static std::vector<StrokeCatalogEntry> stroke_catalog();
  [[nodiscard]] StrokeDescribeResult describe_strokes(std::span<const std::string> targets) const;
  // One undo step through the Pencil's begin/append/commit (cancelled on any failure), Clean Up Path,
  // Recognize Shapes, the pressure profile or the Brushes panel's Apply; refusals change nothing.
  [[nodiscard]] StrokeEditReceipt edit_strokes(const AutomationState& expected, const StrokeEditRequest& request);
  // API-013: a page of the installed font faces (the font browser's search), and each Text's content,
  // font, layout, binding, spans, formatting ranges and text tracks. Side-effect free.
  [[nodiscard]] TextFontsResult text_fonts(std::string_view query, std::size_t offset, std::size_t limit) const;
  [[nodiscard]] TextDescribeResult describe_text(std::span<const std::string> targets) const;
  // One undo step: Text creation with explicit content, a code-point range replacement or typography on a
  // range (the in-place session) or the whole object (the inspector); refusals change nothing.
  [[nodiscard]] TextEditReceipt edit_text(const AutomationState& expected, const TextEditRequest& request);
  // API-014: each target's base appearance entries, material and entry tracks. Side-effect free.
  [[nodiscard]] AppearanceDescribeResult describe_appearance(std::span<const std::string> targets) const;
  // One undo step through AppearanceCommands (entry structure, values, material, stops) or the colour
  // picker's component edit over explicit entries; refusals change nothing.
  [[nodiscard]] AppearanceEditReceipt edit_appearance(const AutomationState& expected, const AppearanceEditRequest& request);
  // API-015: each target's Style tags and (with `effects`) FX stacks with parameter base values. Side-effect free.
  [[nodiscard]] StyleDescribeResult describe_styles(std::span<const std::string> targets, bool effects) const;
  // One undo step through StyleCommands (Style tags) or EffectCommands (FX stack, parameters); refusals
  // change nothing.
  [[nodiscard]] EffectEditReceipt edit_effects(const AutomationState& expected, const EffectEditRequest& request);
  // LF-1: explicit Lens Flare FX (1 to 16) with their ordered elements and matching look. Side-effect free.
  [[nodiscard]] LensFlareDescribeResult describe_lens_flares(std::span<const EffectRef> effects) const;
  // One undo step: an element added, removed, duplicated, moved, renamed or set, or a starter look applied, through
  // EffectCommands::set_effect_properties (desktop keying); refusals change nothing. `created` lists new elements.
  [[nodiscard]] EffectEditReceipt edit_lens_flare(const AutomationState& expected, const LensFlareEditRequest& request);
  // FXG-1: an FX Graph's nodes (with their member FX kinds) and image wiring. Side-effect free.
  [[nodiscard]] FxGraphDescription describe_fx_graph(const EffectRef& graph) const;
  // One undo step through EffectCommands' FX Graph commands: add, remove or move a node, or
  // connect or disconnect an image input; refusals change nothing. `created` lists a new node.
  [[nodiscard]] EffectEditReceipt edit_fx_graph(const AutomationState& expected, const FxGraphEditRequest& request);
  // API-036: resolves explicit FX Baker items (1 to 16, each named once). With `expected` (Bake, Clear Bake) the
  // edit precondition applies and, for `bake`, every owner must be on an artboard. Side-effect free.
  [[nodiscard]] FxBakePlan plan_fx_bakes(const AutomationState* expected, std::span<const EffectRef> bakers,
                                         bool bake) const;
  // API-016: the transport and timeline settings, and the tracks affecting explicit targets. Side-effect free.
  [[nodiscard]] TimelineStatus timeline_status() const;
  [[nodiscard]] TimelineDescribeResult describe_timeline(std::span<const std::string> targets, std::string_view prefix) const;
  // Transport (no history), settings, explicit-frame keys and the desktop's key/track/clipboard commands
  // with the explicit keys as their context; at most one undo step; refusals change nothing.
  [[nodiscard]] TimelineEditReceipt edit_timeline(const AutomationState& expected, const TimelineEditRequest& request);
  // API-017: render settings of explicit artboards (side-effect free), their edits through
  // ArtboardCommands::apply_render_settings and its local history, and the plan of one export (no file access
  // beyond destination checks; binds identity, lineage, revision and history like a save).
  [[nodiscard]] OutputDescribeResult describe_output(std::span<const std::string> artboards) const;
  [[nodiscard]] OutputEditReceipt edit_output(const AutomationState& expected, const OutputEditRequest& request);
  [[nodiscard]] OutputExportPlan plan_export(const AutomationState& expected, const OutputExportRequest& request) const;
  // API-018: media objects (side-effect free), plans of a placement or source edit (file checks only), and the
  // commits of desktop-prepared sources: Place / Import SVG / Place Photoshop Layers through create()'s context,
  // Relink / Update Image and Reset to Native Size on explicit targets. One undo step; refusals change nothing.
  [[nodiscard]] MediaDescribeResult describe_media(std::span<const std::string> targets) const;
  [[nodiscard]] MediaPlan plan_media_place(const AutomationState& expected, const MediaPlaceRequest& request) const;
  [[nodiscard]] MediaPlan plan_media_edit(const AutomationState& expected, const MediaEditRequest& request) const;
  // `render_passes`: EXRs Place detected as render passes (PASS-001), placed as groups in the same step.
  [[nodiscard]] HierarchyReceipt place_media(const AutomationState& expected, const MediaPlaceRequest& request,
                                             std::vector<ImageIntent> prepared);
  [[nodiscard]] HierarchyReceipt place_media(const AutomationState& expected, const MediaPlaceRequest& request,
                                             std::vector<ImageIntent> prepared,
                                             std::vector<RenderPassPlacement> render_passes);
  [[nodiscard]] HierarchyReceipt import_media(const AutomationState& expected, const MediaPlaceRequest& request,
                                              const application::SvgArtwork& artwork, bool photoshop);
  // PASS-001 Beauty Pass Only: each target Render Passes group becomes one image of its named pass
  // (target ID, pass name; the desktop resolves the beauty pass). One undo step; `changed` lists the images.
  [[nodiscard]] MediaEditReceipt use_single_render_pass(const AutomationState& expected,
                                                        const std::vector<std::pair<std::string, std::string>>& targets);
  [[nodiscard]] MediaEditReceipt edit_media(const AutomationState& expected, const MediaEditRequest& request);
  [[nodiscard]] MediaEditReceipt edit_media(const AutomationState& expected, const MediaEditRequest& request,
                                            std::vector<ImageIntent> prepared);
  // API-035: Import Alembic (CameraCommands::place_alembic through create()'s context) and Reload / Relink of
  // ABC References from sources the desktop read off the editor thread (one reference: replace_alembic; several:
  // ReferenceCommands::apply_reference_changes, as the inspector's multi-selection does). One undo step.
  [[nodiscard]] HierarchyReceipt place_alembic(const AutomationState& expected, const MediaPlaceRequest& request,
                                               AlembicReferenceIntent prepared);
  [[nodiscard]] MediaEditReceipt edit_alembic(const AutomationState& expected, const MediaEditRequest& request,
                                              std::vector<std::pair<Uuid, AlembicReferenceIntent>> prepared);
  // API-019: the document's swatches (side-effect free) and one SwatchCommands step per edit; ASE export writes
  // only the named file. Library assets: the plan of a Save Selection to Library, its commit of the prepared
  // library edit, and Insert Native Asset through create()'s context.
  [[nodiscard]] MaterialDescribeResult describe_materials(std::span<const std::string> materials,
      std::span<const std::string> owners) const;
  [[nodiscard]] SwatchDescribeResult describe_swatches(std::span<const std::string> swatches) const;
  [[nodiscard]] SwatchEditReceipt edit_swatches(const AutomationState& expected, const SwatchEditRequest& request);
  [[nodiscard]] LibrarySavePlan plan_library_save(const AutomationState& expected, const LibrarySaveRequest& request) const;
  [[nodiscard]] LibraryReceipt save_library_asset(const AutomationState& expected,
                                                  std::shared_ptr<const AssetLibraryEdit> edit);
  [[nodiscard]] HierarchyReceipt place_library_asset(const AutomationState& expected, const CreateRequest& context,
                                                     const application::NativeAsset& asset, const std::string& name);
  [[nodiscard]] HierarchyReceipt apply_library_preset(const AutomationState&, const application::NativeAsset&,
                                                      const std::string& name, const std::vector<LibraryInputAssignment>&);
  // API-020: graph tags on explicit objects or explicit graph refs (side-effect free), and one NodeGraphCommands
  // step per edit over explicit graph refs and node IDs; refusals change nothing.
  [[nodiscard]] GraphDescribeResult describe_graphs(std::span<const std::string> targets,
                                                    std::span<const GraphRefSpec> graphs) const;
  [[nodiscard]] GraphEditReceipt edit_graphs(const AutomationState& expected, const GraphEditRequest& request);
  // API-021: Paint Layers, Live Paint groups and Masks (side-effect free); a Paint Layer through API-006's creation
  // flow; one paint, fill, pixel selection, Live Paint or Mask command per edit over explicit IDs.
  [[nodiscard]] PaintDescribeResult describe_paint(std::span<const std::string> targets) const;
  [[nodiscard]] HierarchyReceipt create_paint_layer(const AutomationState& expected, const CreateRequest& context);
  [[nodiscard]] PaintEditReceipt edit_paint(const AutomationState& expected, const PaintEditRequest& request,
                                            const PaintSampler* sampler = nullptr);
  [[nodiscard]] PaintEditReceipt edit_masks(const AutomationState& expected, const MaskEditRequest& request);
  // API-037: Content-Aware Fill. The plan resolves the explicit layer and its active pixel selection (Sample All
  // Layers renders the visible artwork through `sampler`); the commit applies a worker's `run_content_fill` result
  // in one step while the layer pixels and the selection are unchanged. Neither changes the caller's selection.
  [[nodiscard]] ContentFillPlan plan_content_fill(const AutomationState& expected, const ContentFillRequest& request,
                                                  const PaintSampler* sampler = nullptr);
  [[nodiscard]] PaintEditReceipt commit_content_fill(const ContentFillPlan& plan, ContentFillTiles&& tiles);
  // API-022: Drawing Layers' drawings and exposures (side-effect free; `frame` defaults to the playhead); a Drawing
  // Layer through API-006's creation flow; one cel, timing or stroke command per edit on an explicit layer, with
  // the explicit frame as the playhead for that command only.
  [[nodiscard]] DrawingDescribeResult describe_drawings(std::span<const std::string> layers,
                                                        std::optional<std::int32_t> frame) const;
  [[nodiscard]] HierarchyReceipt create_drawing_layer(const AutomationState& expected, const CreateRequest& context);
  [[nodiscard]] DrawingEditReceipt edit_drawings(const AutomationState& expected, const DrawingEditRequest& request);
  // API-023: one MotionCommands edit (presets, curve presets, profiles/handoffs, dormant motion, position offsets,
  // bake) with the explicit keys as the key-selection context; one undo step; refusals change nothing.
  [[nodiscard]] MotionEditReceipt edit_motion(const AutomationState& expected, const MotionEditRequest& request);
  // API-024: markers, clip timing and audio output of explicit artboards (side-effect free; default the active one);
  // one native marker, clip timing, Retime Mode, audio output or exposure sheet command per edit.
  [[nodiscard]] EditorialDescribeResult describe_editorial(std::span<const std::string> artboards) const;
  [[nodiscard]] EditorialEditReceipt edit_editorial(const AutomationState& expected, const EditorialEditRequest& request);
  // API-025: spatial objects of explicit targets or artboards (side-effect free; base intent); a camera, light,
  // catcher or perspective object through API-006's creation flow; one solid, output camera, catcher placement,
  // environment image or Move in 3D command per edit with the explicit IDs as its context.
  [[nodiscard]] SceneDescribeResult describe_scene(std::span<const std::string> targets,
                                                   std::span<const std::string> artboards) const;
  [[nodiscard]] HierarchyReceipt create_scene_object(const AutomationState& expected, const CreateRequest& request);
  [[nodiscard]] SceneEditReceipt edit_scene(const AutomationState& expected, const SceneEditRequest& request);
  // API-026: constraint tag stacks, Rig Bindings/Bones and Point Selection tags of explicit IDs (side-effect free);
  // one ConstraintCommands, rig or Point Selection tag command per edit with explicit IDs as its context.
  [[nodiscard]] ConstraintDescribeResult describe_constraints(std::span<const std::string> owners) const;
  [[nodiscard]] RigEditReceipt edit_constraints(const AutomationState& expected, const ConstraintEditRequest& request);
  [[nodiscard]] RigDescribeResult describe_rigs(std::span<const std::string> targets) const;
  [[nodiscard]] RigEditReceipt edit_rigs(const AutomationState& expected, const RigEditRequest& request);
  [[nodiscard]] PointTagDescribeResult describe_point_tags(std::span<const std::string> curves) const;
  [[nodiscard]] RigEditReceipt edit_point_tags(const AutomationState& expected, const PointTagEditRequest& request);
  // Retargeting R1: the Character Definitions of explicit roots (side-effect free), Suggest Chains for one root with
  // the given synonym list (side-effect free; nothing is stored), and one Define, Set or Remove per edit.
  [[nodiscard]] CharacterDescribeResult describe_characters(std::span<const std::string> targets) const;
  // With `template_id`, the suggestion starts from that character template.
  [[nodiscard]] CharacterSuggestResult suggest_character_chains(const std::string& owner, const RigSynonyms& synonyms,
                                                                const std::string& template_id = {}) const;
  [[nodiscard]] CharacterEditReceipt edit_characters(const AutomationState& expected, const CharacterEditRequest& request);
  // Retargeting R2: the document's Retarget Maps with their reports (and Suggest Pairs when asked; side-effect free),
  // and one Create, Set, Remove, Make Reverse or Mirror per edit.
  [[nodiscard]] RetargetMapDescribeResult describe_retarget_maps(const RetargetMapDescribeRequest& request) const;
  [[nodiscard]] RetargetMapEditReceipt edit_retarget_maps(const AutomationState& expected,
                                                          const RetargetMapEditRequest& request);
  // API-027: physics worlds, bodies, forces and joints of explicit targets or artboards (side-effect free); a force or
  // joint through API-006's creation flow; one PhysicsCommands command per edit with explicit IDs as its context; the
  // plan of a bake (prepared on a desktop worker) and its commit at the planned state.
  [[nodiscard]] PhysicsDescribeResult describe_physics(std::span<const std::string> targets,
                                                       std::span<const std::string> artboards) const;
  [[nodiscard]] HierarchyReceipt create_physics_object(const AutomationState& expected, const CreateRequest& request);
  [[nodiscard]] PhysicsEditReceipt edit_physics(const AutomationState& expected, const PhysicsEditRequest& request);
  [[nodiscard]] PhysicsBakePlan plan_physics_bake(const AutomationState& expected, const PhysicsBakeRequest& request) const;
  [[nodiscard]] PhysicsEditReceipt commit_physics_bake(const AutomationState& planned, PhysicsBakeResult&& result);
  // API-028: Motion Trackers and tracks of explicit trackers/footage and one track's samples per timeline frame
  // (side-effect free); one TrackingCommands command per edit; the start of a point-tracking run over a frame range.
  [[nodiscard]] TrackingDescribeResult describe_tracking(std::span<const std::string> targets) const;
  [[nodiscard]] TrackingSamplesResult tracking_samples(const std::string& tracker, const std::string& track,
                                                       std::int32_t first, std::int32_t last) const;
  [[nodiscard]] TrackingEditReceipt edit_tracking(const AutomationState& expected, const TrackingEditRequest& request);
  [[nodiscard]] TrackingRunReceipt start_tracking(const AutomationState& expected, const TrackingRunRequest& request);
  // API-045: one tracker's analysis inputs and accepted camera solve (side-effect free; `cameras`/`landmarks` page
  // offsets); one TrackingCommands command per solve/surface/mask/lens/scene edit; the start of Camera Track / Solve.
  [[nodiscard]] TrackingSolveDescribeResult describe_tracking_solve(const std::string& tracker, std::size_t cameras,
                                                                    std::size_t landmarks) const;
  [[nodiscard]] TrackingEditReceipt edit_tracking_solve(const AutomationState& expected, const TrackingSolveEditRequest& request);
  [[nodiscard]] TrackingRunReceipt start_camera_solve(const AutomationState& expected, const TrackingCameraRequest& request);
  // API-045 Lens Calibration: the dialog's scan and fit of a placed calibration clip as one run; Apply is one step.
  [[nodiscard]] TrackingCalibrationStart start_lens_calibration(const AutomationState& expected,
                                                                const TrackingCalibrationRequest& request);
  [[nodiscard]] TrackingEditReceipt apply_lens_calibration(const TrackingCalibrationRun& run,
                                                           const TrackingCalibrationSnapshot& snapshot);
  // Point Cloud > Mesh: one explicit Gaussian Splat's point selection and Mesh job (side-effect free);
  // one SplatPointCommands command per edit: select points, clear the selection, Delete Points, and
  // the start or stop of the Mesh job (the desktop's timer places the finished mesh).
  [[nodiscard]] SplatPointsStatus splat_points_status(const std::string& target) const;
  [[nodiscard]] SplatPointsReceipt edit_splat_points(const AutomationState& expected,
                                                     const SplatPointsRequest& request);
  // API-029: 3D Particle Systems and their particle objects of explicit targets or artboards (side-effect free); a
  // particle object of any role through API-006's creation flow; the inspector's look gradient over explicit IDs.
  [[nodiscard]] ParticleDescribeResult describe_particles(std::span<const std::string> targets,
                                                          std::span<const std::string> artboards) const;
  [[nodiscard]] HierarchyReceipt create_particle_object(const AutomationState& expected, const CreateRequest& request);
  [[nodiscard]] ParticleEditReceipt set_particle_gradient(const AutomationState& expected,
                                                          const ParticleGradientRequest& request);
  // An Avoid's Objects list (particles-3d.md 7.4) over explicit IDs, through the inspector list's own edits.
  [[nodiscard]] ParticleEditReceipt set_particle_objects(const AutomationState& expected,
                                                         const ParticleObjectsRequest& request);
  // API-030: the Audio FX tags, effect stacks and Curve Probes of explicit clips or artboards (side-effect free); one
  // ImageCommands Audio FX command per edit with explicit clips, chains, effects, probes or layers as its context.
  [[nodiscard]] AudioDescribeResult describe_audio(std::span<const std::string> targets,
                                                   std::span<const std::string> artboards) const;
  [[nodiscard]] AudioEditReceipt edit_audio(const AutomationState& expected, const AudioEditRequest& request);
  // API-040: the document's color settings and the Precision override of explicit objects (side-effect free); one
  // ColorCommands command per edit (the Edit menu's and Artboard Manager's document color commands).
  [[nodiscard]] ColorDescribeResult describe_color(std::span<const std::string> targets) const;
  [[nodiscard]] ColorEditReceipt edit_color(const AutomationState& expected, const ColorEditRequest& request);
  // API-042: the Bones under explicit targets with the desktop's rig session state, and Poses tags (side-effect free);
  // one Objects › Rig / Bone quick bar / Poses command per edit in an explicit Setup Mode / Mirror Bones / Mirror
  // Posing state (restored afterwards); a pose library asset's pose applied to explicit rig objects.
  [[nodiscard]] BoneDescribeResult describe_bones(std::span<const std::string> targets, bool artboard_space) const;
  [[nodiscard]] RigEditReceipt edit_custom_interface(const AutomationState&, std::span<const std::string>, const std::vector<CustomProperty>&, const std::vector<CustomPropertyGroup>&, bool asset_interface);
  [[nodiscard]] RigEditReceipt unpack_preset(const AutomationState&, const Uuid& owner, const Uuid& placement);
  [[nodiscard]] RigEditReceipt edit_bones(const AutomationState& expected, const BoneEditRequest& request);
  [[nodiscard]] PoseDescribeResult describe_poses(std::span<const std::string> targets) const;
  [[nodiscard]] RigEditReceipt edit_poses(const AutomationState& expected, const PoseEditRequest& request);
  [[nodiscard]] RigEditReceipt apply_pose_asset(const AutomationState& expected, std::span<const std::string> targets,
                                                const Document& source, bool mirrored, double amount,
                                                const BoneSessionFlags& flags);
  // API-043: attachment points and Live Dimensions of explicit objects (side-effect free); a Dimension between two
  // explicit attachment points through API-006's creation flow; an endpoint re-attached on explicit Dimensions (Pick
  // Start/End); Create Selection Object from explicit members through the same flow.
  [[nodiscard]] DimensionDescribeResult describe_dimensions(std::span<const std::string> targets) const;
  [[nodiscard]] HierarchyReceipt create_dimension(const AutomationState& expected, const DimensionCreateRequest& request);
  [[nodiscard]] HierarchyReceipt attach_dimension(const AutomationState& expected, const DimensionAttachRequest& request);
  [[nodiscard]] HierarchyReceipt create_selection_object(const AutomationState& expected, const CreateRequest& members);

 private:
  [[nodiscard]] std::optional<LifecycleRefusal> edit_precondition(const AutomationState& expected) const;
  // API-006's creation flow: the references become `run`'s creation context; an empty `run` is an unknown kind.
  [[nodiscard]] HierarchyReceipt create_in_context(const AutomationState& expected, const CreateRequest& request,
                                                   bool wraps_by_default,
                                                   const std::function<ActionResult(CreationMode)>& run);
  EditorCore& editor_;
};

}  // namespace vecto::core
