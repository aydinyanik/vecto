#pragma once
#include "vecto/core/fx_branch_source.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/artboard_seamless.hpp"
#include "vecto/core/artboard_grid.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/reference_organization.hpp"
#include "vecto/core/pixel_selection.hpp"
#include <memory>
#include <mutex>
#include <stop_token>
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/document_change_log.hpp"
#include "vecto/core/document_index.hpp"
#include "vecto/core/frame_state.hpp"
#include "vecto/core/physics_family.hpp"
#include "vecto/core/attachment_family.hpp"
#include "vecto/core/raster_family.hpp"
#include "vecto/core/color_family.hpp"
#include "vecto/core/swatch_family.hpp"
#include "vecto/core/data_source.hpp"
#include "vecto/core/surface_material_family.hpp"
#include "vecto/core/appearance_family.hpp"
#include "vecto/core/effect_family.hpp"
#include "vecto/core/hierarchy_family.hpp"
#include "vecto/core/solid_family.hpp"
#include "vecto/core/plane_family.hpp"
#include "vecto/core/area_light_family.hpp"
#include "vecto/core/layer_3d_family.hpp"
#include "vecto/core/object_constraint_family.hpp"
#include "vecto/core/motion_tracking_family.hpp"
#include "vecto/core/mask_family.hpp"
#include "vecto/core/spline_3d_family.hpp"
#include "vecto/core/node_reads_slot.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/rig_symmetry.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/character_template.hpp"
#include "vecto/core/rendering_space.hpp"
// End of family headers.

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::core {

// Types the API names; callers that use them include their headers.
struct ActionResult;
struct AffineTransform;
enum class AnimationInterpolation : std::uint8_t;
struct AnimationKeyEdit;
struct AnimationMotionConnection;
struct AnimationProcedure;
struct AnimationPropertyAddress;
struct AnimationTrack;
struct AnimationTrackSettings;
struct ArtboardIntent;
struct ArtboardAudioOutput;
struct AttachmentRole;
struct AttachmentTag;
struct BendIntent;
struct BlendIntent;
struct BooleanIntent;
struct CollapsedBranch;
enum class ColorHueRoute : std::uint8_t;
enum class DeformerKind : std::uint8_t;
struct DocumentSwatches;
struct DocumentSurfaceMaterials;
struct EffectorIntent;
enum class EffectorKind : std::uint8_t;
struct FieldIntent;
enum class FieldKind : std::uint8_t;
struct FluidIntent;
struct FxGraphOverrides;
struct GenerateModifierIntent;
enum class GenerateModifierKind : std::uint8_t;
struct GeneratedSelectionOutputs;
struct GroupIntent;
struct HierarchyAnimationChoices;
struct HierarchyTarget;
struct IccProfileRef;
enum class IgnoreClip : std::uint8_t;
struct ImageIntent;
struct InstanceIntent;
struct InstanceOverride;
struct KeyMove;
struct NodeGraphRef;
struct NodeGraphTag;
struct NodeIntent;
enum class NodeKind : std::uint8_t;
struct ObjectAppearanceIntent;
struct PaintLayerIntent;
struct PathContourIntent;
struct PathIntent;
struct PathPressureKnot;
struct PhysicsBakeIntent;
struct PhysicsConstraintIntent;
struct PhysicsForceIntent;
struct MaskObjectIntent;
struct Spline3DIntent;
struct PhysicsWorldIntent;
struct PointCloudIntent;
struct PointCloudPoint;
struct PointGeneratorIntent;
struct PointSelectionTag;
struct PointSourceIntent;
struct PrimitiveIntent;
enum class PrimitiveKind : std::uint8_t;
struct ProofSetup;
struct PropertyBinding;
struct RasterExportPreset;
enum class ResizeAnchor : std::uint8_t;
struct RevisionChanges;
struct RigidBodyIntent;
struct RopeIntent;
struct SolidIntent;
struct PlaneIntent;
struct AreaLightIntent;
struct Layer3DIntent;
struct ObjectConstraints;
struct SoundObjectIntent;
struct StyleDefinitionIntent;
struct StyleTagIntent;
struct TextIntent;
struct TrackKeyRef;
struct VectoObjectIntent;
struct PhysicsPose;
class FrameDocument;
class Document;
struct MotionTrackerIntent;
struct LayoutEvaluationCache;
class LayoutEvaluationScope;

namespace detail {
// The layout evaluation bound to one Document object (see LayoutEvaluationScope). A copy is
// another object, and an assigned document has other content: both start unbound.
class LayoutBinding final {
 public:
  LayoutBinding() noexcept = default;
  LayoutBinding(const LayoutBinding&) noexcept {}
  LayoutBinding& operator=(const LayoutBinding&) noexcept { cache = nullptr; return *this; }
  ~LayoutBinding() = default;
  mutable LayoutEvaluationCache* cache{};
};

// Document's family APIs, reached as named members (`document.physics.rope(id)`).
// Each family holds only a reference to its Document, so copying or moving a
// Document binds the new copy's families to it and Document's own copy stays
// member-wise.
class DocumentFamilies {
public:
  PhysicsFamily physics{self()};
  AttachmentFamily attachments{self()};
  RasterFamily raster{self()};
  ColorFamily color{self()};
  SwatchFamily swatches{self()};
  DataFamily data{self()};
  SurfaceMaterialFamily surface_materials{self()};
  AppearanceFamily appearance{self()};
  EffectFamily effects{self()};
  HierarchyFamily hierarchy{self()};
  SolidFamily solids{self()};
  PlaneFamily planes{self()};
  AreaLightFamily area_lights{self()};
  Layer3DFamily layers_3d{self()};
  ObjectConstraintFamily object_constraints{self()};
  MotionTrackingFamily motion_tracking{self()};
  MaskFamily masks{self()};
  Spline3DFamily splines_3d{self()};
  CustomPropertyFamily custom_properties{self()};
  RigSymmetryFamily rig_symmetry{self()};
  CharacterFamily characters{self()};
  CharacterTemplateFamily character_templates{self()};

protected:
  DocumentFamilies() noexcept = default;
  DocumentFamilies(const DocumentFamilies&) noexcept : DocumentFamilies() {}
  DocumentFamilies& operator=(const DocumentFamilies&) noexcept { return *this; }
  ~DocumentFamilies() = default;

private:
  [[nodiscard]] Document& self() noexcept;
};
}  // namespace detail

class Document final : public detail::DocumentFamilies {
public:
  static constexpr std::uint32_t schema_version = 160;
  [[nodiscard]] const std::vector<FxBranchSource>& fx_branch_sources() const noexcept;
  [[nodiscard]] const FxBranchSource* find_fx_branch_source(const Uuid&) const noexcept;
  [[nodiscard]] bool register_fx_branch_source(const FxBranchSource&);
  [[nodiscard]] bool apply_artboard_settings(const ArtboardIntent&, ResizeAnchor, bool resize_artwork);
  [[nodiscard]] bool apply_render_settings(const ArtboardIntent&);
  // Rebase isolated render edits into history snapshots, independent of their locks.
  void rebase_render_settings(const ArtboardIntent& before, const ArtboardIntent& after);
  [[nodiscard]] bool replace_point_selection_tags(
      const Uuid& owner, std::vector<PointSelectionTag> tags);



  [[nodiscard]] const std::vector<PointGeneratorIntent>& point_generators() const noexcept;
  [[nodiscard]] const PointGeneratorIntent* find_point_generator(const Uuid&) const noexcept;
  [[nodiscard]] const PointSourceIntent* point_source(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create_point_generator(const HierarchyTarget&, TransformIntent = {});
  [[nodiscard]] bool replace_point_generator(const Uuid&, PointGeneratorIntent);
  Document();
  explicit Document(bool create_default_artboard);
  // Defined with document.cpp, where every stored intent type is complete; this
  // header only forward-declares some of them.
  Document(const Document&);
  Document(Document&&) noexcept;
  Document& operator=(const Document&);
  Document& operator=(Document&&) noexcept;
  ~Document();
  [[nodiscard]] static Document make_new();
  [[nodiscard]] const Uuid &id() const noexcept;
  [[nodiscard]] const ArtboardIntent &artboard() const noexcept;
  [[nodiscard]] const std::vector<ArtboardIntent> &artboards() const noexcept;
  [[nodiscard]] const std::vector<TextIntent> &texts() const noexcept;
  [[nodiscard]] const std::vector<GroupIntent> &groups() const noexcept;
  [[nodiscard]] const std::vector<InstanceIntent> &instances() const noexcept;
  [[nodiscard]] const std::vector<BendIntent> &bends() const noexcept;
  [[nodiscard]] const std::vector<BooleanIntent> &booleans() const noexcept;
  [[nodiscard]] const std::vector<BlendIntent> &blends() const noexcept;
  [[nodiscard]] const std::vector<GenerateModifierIntent> &
  generate_modifiers() const noexcept;
  [[nodiscard]] const std::vector<EffectorIntent> &effectors() const noexcept;
  [[nodiscard]] const std::vector<FieldIntent> &fields() const noexcept;
  [[nodiscard]] const std::vector<PrimitiveIntent> &primitives() const noexcept;
  [[nodiscard]] const std::vector<PathIntent> &paths() const noexcept;
  [[nodiscard]] const std::vector<PointCloudIntent> &point_clouds() const noexcept;
  [[nodiscard]] const TimelineIntent& timeline() const noexcept;
  [[nodiscard]] const TimelineIntent& timeline(const Uuid& artboard) const noexcept;
  // Track access states what the caller means.
  //
  // Base edit: reads or writes the direct tracks deliberately.
  [[nodiscard]] const std::vector<AnimationTrack>& base_animation_tracks() const noexcept;
  [[nodiscard]] const AnimationTrack* find_base_animation_track(const Uuid& id) const noexcept;
  [[nodiscard]] const AnimationTrack* find_base_animation_track(
      const Uuid& owner, std::string_view property) const noexcept;

  // Composed read: every track that moves a composed value, for time dependency scans.
  // Without layer tracks this is exactly the Base vector.
  [[nodiscard]] const std::vector<AnimationTrack>& composed_read_animation_tracks() const noexcept;
  [[nodiscard]] const AnimationTrack* find_composed_read_animation_track(const Uuid& id) const noexcept {
    return find_container_animation_track(id);
  }
  // The channel's Base track, otherwise the first layer track on it.
  [[nodiscard]] const AnimationTrack* find_composed_read_animation_track(
      const Uuid& owner, std::string_view property) const noexcept;

  // Container-aware: every container's tracks, because the Timeline lists them all. Lookup by
  // track ID spans all containers; lookup by channel follows the selected layer.
  [[nodiscard]] const std::vector<AnimationTrack>& container_animation_tracks() const noexcept {
    return composed_read_animation_tracks();
  }
  [[nodiscard]] const AnimationTrack* find_container_animation_track(const Uuid& id) const noexcept;
  [[nodiscard]] const AnimationTrack* find_container_animation_track(
      const Uuid& owner, std::string_view property) const noexcept;

  // Raw only: read outside the sampler, so the property cannot be layered.
  [[nodiscard]] const std::vector<AnimationTrack>& raw_only_animation_tracks() const noexcept {
    return base_animation_tracks();
  }
  [[nodiscard]] const AnimationTrack* find_raw_only_animation_track(const Uuid& id) const noexcept {
    return find_base_animation_track(id);
  }
  [[nodiscard]] const AnimationTrack* find_raw_only_animation_track(
      const Uuid& owner, std::string_view property) const noexcept {
    return find_base_animation_track(owner, property);
  }

  // Animation layers, in composition order (animation_layers.hpp).
  [[nodiscard]] const std::vector<AnimationLayer>& animation_layers() const noexcept;
  [[nodiscard]] const AnimationLayer* find_animation_layer(const Uuid& id) const noexcept;
  // The layer a track belongs to; nullptr for Base tracks.
  [[nodiscard]] const AnimationLayer* animation_layer_holding_track(const Uuid& track) const noexcept;
  [[nodiscard]] std::optional<Uuid> add_animation_layer(const Uuid& root, std::string name);
  [[nodiscard]] bool delete_animation_layer(const Uuid& id);
  [[nodiscard]] bool rename_animation_layer(const Uuid& id, std::string name);
  // Authored settings. A keyed setting is edited through its Base control track instead.
  [[nodiscard]] bool set_animation_layer_weight(const Uuid& id, double weight);
  [[nodiscard]] bool set_animation_layer_enabled(const Uuid& id, bool enabled);
  // `rebase` applies the mode table: switching to Additive measures each channel from its first
  // key. Sampled playback writes without it. Additive is refused while the layer holds Scale.
  [[nodiscard]] bool set_animation_layer_blend(const Uuid& id, AnimationLayerBlend blend, bool rebase);
  // Structural edits: entries must lie inside the root, each object once, with a family.
  [[nodiscard]] bool set_animation_layer_mask(const Uuid& id, std::vector<AnimationLayerMaskEntry> mask);
  // Moves the layer one place among the layers on its root: -1 down, +1 up.
  [[nodiscard]] bool move_animation_layer(const Uuid& id, int direction);
  // Folds the layer into the next layer down that can take it, or into Base, keeping the
  // composed result, then deletes it. Returns why it cannot, with nothing changed; empty on success.
  [[nodiscard]] std::string merge_animation_layer_down(const Uuid& id);
  // Keys every channel of the layer so it contributes nothing at this frame.
  [[nodiscard]] bool zero_animation_layer_keys(const Uuid& id, double frame, AnimationInterpolation interpolation);
  [[nodiscard]] const AnimationLayerView& animation_layer_view() const noexcept { return animation_layer_view_; }
  // Session state: no history, no revision. The caller republishes when Solo changes.
  void set_animation_layer_view(AnimationLayerView view) noexcept { animation_layer_view_ = std::move(view); }
  // Publishes a new revision for what the layers move, for changes that are not document edits.
  void republish_animation_layers();
  // A sampled snapshot's authored value of a channel only layers animate.
  [[nodiscard]] std::optional<double> animation_layer_authored_value(
      const Uuid& owner, std::string_view property) const noexcept;

  // Animation clips (animation_clips.hpp): sources and the clips that place them.
  [[nodiscard]] const std::vector<AnimationSource>& animation_sources() const noexcept;
  [[nodiscard]] const std::vector<AnimationClip>& animation_clips() const noexcept;
  [[nodiscard]] const AnimationSource* find_animation_source(const Uuid& id) const noexcept;
  [[nodiscard]] const AnimationClip* find_animation_clip(const Uuid& id) const noexcept;
  // Retarget Maps (retarget_map.hpp), stored with the clips.
  [[nodiscard]] const std::vector<RetargetMap>& retarget_maps() const noexcept;
  // Adds or replaces a map by ID and rebinds the clips playing through it; why not, or empty.
  [[nodiscard]] std::string set_retarget_map(RetargetMap map);
  // Removes a map no clip plays through; why not, or empty.
  [[nodiscard]] std::string remove_retarget_map(const Uuid& map);
  // A clip's Root Motion override; empty takes the map's default or Absolute.
  [[nodiscard]] bool set_animation_clip_root_motion(const Uuid& clip, std::optional<RootMotion> motion);
  // Create Clip: moves the captured tracks into a new source and places it at identity timing,
  // Inherit on both sides, on the container they came from, so the motion does not change.
  // Returns why it cannot, with nothing changed; empty on success.
  [[nodiscard]] std::string create_animation_clip(const std::vector<Uuid>& selected, Uuid* created = nullptr);
  // Flatten Instance to Keys: writes the clip's result into its container's own tracks, keeping
  // the output, and removes the clip. The source stays. Returns why it cannot; empty on success.
  [[nodiscard]] std::string flatten_animation_clip(const Uuid& clip);
  // Removes the clip; its source stays.
  [[nodiscard]] bool delete_animation_clip(const Uuid& clip);
  [[nodiscard]] bool rename_animation_source(const Uuid& source, std::string name);
  // Actions (GAME-003): assigns a source to the character rooted at `character`, or to none when
  // empty, and sets its Loop. Action metadata, never animated. Why not, or empty on success.
  [[nodiscard]] std::string set_animation_source_character(const Uuid& source, const std::optional<Uuid>& character);
  [[nodiscard]] bool set_animation_source_loop(const Uuid& source, bool loop);
  // GAME-031: replaces a source's events. Each must be valid (valid_animation_event) with an
  // unused ID; frames are clamped into the source's range and the list is ordered by frame.
  // Never animated (D5). Why not, or empty on success; nothing changes on refusal.
  [[nodiscard]] std::string set_animation_source_events(const Uuid& source, std::vector<AnimationEvent> events);
  // New Action from Range: cuts the character's keys at `range.start` and `range.end` without
  // changing the curves, moves what lies between into a new source assigned to the character with
  // the range as its nominal range, and places it over the range with None on both sides. The
  // keys at and outside the range stay, so the output does not change. Refused whole where a cut
  // would change it: procedural motion across a cut, extrapolation other than Hold, or a clip
  // already playing a captured channel there. Empty on success.
  [[nodiscard]] std::string create_animation_action_from_range(const Uuid& character, AnimationClipRange range,
                                                               std::string name, Uuid* created_source = nullptr,
                                                               Uuid* created_clip = nullptr);
  // Timing edits (move, trim, stretch, Repeat, Before and After) on several clips at once, refused
  // whole when any timing is invalid or would make a third overlap. Empty on success.
  [[nodiscard]] std::string set_animation_clip_timings(const std::vector<std::pair<Uuid, AnimationClipTiming>>& edits);
  // Blend In and Blend Out in scene frames; a keyed one is edited through its control track instead.
  [[nodiscard]] bool set_animation_clip_blend(const Uuid& clip, double blend_in, double blend_out);
  // Cuts the clip at a scene frame into two clips sharing its source and mapping, so nothing moves.
  [[nodiscard]] std::string split_animation_clip(const Uuid& clip, double frame, Uuid* created = nullptr);
  // Copies clips sharing their sources, None before and after: moved by `offset` frames, or each
  // placed right after itself. Empty on success.
  [[nodiscard]] std::string duplicate_animation_clips(const std::vector<Uuid>& clips, std::optional<double> offset,
                                                      std::vector<Uuid>* created = nullptr);
  // Gives each clip its own copy of its source.
  [[nodiscard]] std::string make_animation_clips_unique(const std::vector<Uuid>& clips);
  // Places a source again on Base or a layer, bound to the objects it was captured from, starting
  // at `start`. A source from another frame rate plays at its original speed.
  [[nodiscard]] std::string place_animation_source(const Uuid& source, const std::optional<Uuid>& layer, double start,
                                                   Uuid* created = nullptr);
  // Apply Clip: places a source on the character `root` through its binding plan
  // (animation_clip_binding.hpp), `chosen` overriding name matches. Refused whole while any slot or
  // channel is unresolved. With `retarget_map` the source plays through that map instead, refused
  // while it leaves anything the source moves unpaired. `root_motion` overrides the map's default.
  [[nodiscard]] std::string apply_animation_source(const Uuid& source, const Uuid& root, const std::optional<Uuid>& layer,
                                                   double start, const std::vector<AnimationClipBinding>& chosen,
                                                   std::optional<RootMotion> root_motion,
                                                   const std::optional<Uuid>& retarget_map = std::nullopt,
                                                   Uuid* created = nullptr);
  // After a duplicate: every clip whose lane root was copied plays the copy too, sharing its source
  // at the same frames. `copied` maps old ID text to new IDs, as copy_hierarchy_into reports it.
  void copy_animation_clips(const std::unordered_map<std::string, Uuid>& copied);
  // Every clip placing this source; objects whose samples change when it is edited.
  [[nodiscard]] std::vector<Uuid> animation_source_targets(const Uuid& source) const;
  // The drawing editors' write of a Drawing Layer sheet read through drawing_sheet_for_edit
  // (animation_clip_sheets.hpp): in Edit Source the exposures go to the edited source in source
  // frames; otherwise to the layer, refused where a clip plays its drawings. Empty on success.
  [[nodiscard]] std::string set_drawing_sheet(const Uuid& layer, DrawingSheetIntent sheet);

  // Compiled binding per base_animation_tracks() entry (empty: legacy dispatch), built
  // once per shared track version. Empty span while that index is unavailable.
  [[nodiscard]] std::span<const PropertyBinding> animation_track_bindings() const noexcept;
  // Positions in base_animation_tracks() of `owner`'s tracks, in storage order, from the same index;
  // valid until the tracks change. Empty optional unless that index is already built (never builds
  // it: a build costs far more than one scan, and an edit leaves it unbuilt).
  [[nodiscard]] std::optional<std::span<const std::size_t>> animation_track_positions(
      const Uuid& owner) const noexcept;
  [[nodiscard]] const ArtboardIntent *
  find_artboard(const Uuid &id) const noexcept;
  [[nodiscard]] const TextIntent *find_text(const Uuid &id) const noexcept;
  [[nodiscard]] const GroupIntent *find_group(const Uuid &id) const noexcept;
  bool set_output_camera(const Uuid& artboard, std::optional<Uuid> camera);
  [[nodiscard]] const InstanceIntent *
  find_instance(const Uuid &id) const noexcept;
  [[nodiscard]] const BendIntent *find_bend(const Uuid &id) const noexcept;
  [[nodiscard]] const BooleanIntent *
  find_boolean(const Uuid &id) const noexcept;
  [[nodiscard]] const BlendIntent *find_blend(const Uuid &id) const noexcept;
  [[nodiscard]] const GenerateModifierIntent *
  find_generate_modifier(const Uuid &id) const noexcept;
  [[nodiscard]] const EffectorIntent *
  find_effector(const Uuid &id) const noexcept;
  [[nodiscard]] const FieldIntent *find_field(const Uuid &id) const noexcept;
  [[nodiscard]] const SoundObjectIntent *find_sound(const Uuid &id) const noexcept;
  [[nodiscard]] const PrimitiveIntent *
  find_primitive(const Uuid &id) const noexcept;
  [[nodiscard]] const PathIntent *find_path(const Uuid &id) const noexcept;
  [[nodiscard]] const PointCloudIntent *
  find_point_cloud(const Uuid &id) const noexcept;
  // In-place access to stored intent. Ids, appearance owners and hierarchy links
  // still change only through the structural mutators. These and the mutators are
  // the only writable paths into the stores; never const_cast a const lookup.
  // Each detaches the store it returns from (see CowVector): pointers and
  // references taken from that store before the call may refer to another copy.
  template <class T> [[nodiscard]] const T* find_node(const Uuid& id) const noexcept;
  template <class T> [[nodiscard]] T* mutable_find(const Uuid& id);
  [[nodiscard]] VectoObjectIntent* mutable_object_of(const Uuid& id);
  [[nodiscard]] TransformIntent* mutable_transform(const Uuid& node);
  // Derived, disposable documents (cache keys, projections) rewrite stores in bulk.
  // Elements are edited in place; ids, owners and hierarchy links must not change.
  template <class T, class F> void mutable_for_each(F&& edit);
  [[nodiscard]] std::vector<AnimationTrack>& mutable_animation_tracks();
  // The container holding this track, detached for editing: its layer, otherwise Base.
  [[nodiscard]] std::vector<AnimationTrack>& mutable_animation_tracks_holding(const Uuid& track);
  [[nodiscard]] std::vector<NodeGraphTag>& mutable_node_groups() { return node_groups_.write(); }
  // Calls visit with the node's concrete intent type; false when no node has the id.
  template <class F> bool visit_node(const Uuid& id, F&& visit) const { return visit_indexed(*this, id, visit); }
  template <class F> bool mutable_visit_node(const Uuid& id, F&& visit) { return visit_indexed(*this, id, visit); }
  // INSTANCE-002 evaluation copies read `overlay`'s node records in place of the
  // stored ones; mutable access still reaches the stored records.
  [[nodiscard]] Document with_node_overlay(std::shared_ptr<const detail::NodeOverlay> overlay) const;
  [[nodiscard]] const detail::NodeOverlay* node_overlay() const noexcept { return node_overlay_.get(); }
  // A copy of node `id`'s record as an overlay record; nullopt for an unknown id.
  [[nodiscard]] std::optional<detail::NodeOverlay::Record> overlay_record(const Uuid& id) const;
  // Assigns `source`'s record of node `id` to this document's; both must index it alike.
  [[nodiscard]] bool copy_node_record(const Document& source, const Uuid& id);
  // The same for the base appearance of `owner`.
  [[nodiscard]] std::shared_ptr<const ObjectAppearanceIntent> overlay_appearance(const Uuid& owner) const;
  [[nodiscard]] bool copy_appearance_record(const Document& source, const Uuid& owner);
  // The overlay's appearance of `owner`, if it replaces the stored one.
  [[nodiscard]] const ObjectAppearanceIntent* overlaid_appearance(const Uuid& owner) const noexcept;
  // Evaluation copies only: per object, the FX parameters its FX Graphs drive
  // (GraphEvaluation::fx_overrides, fx_graph.hpp); empty for authored documents.
  [[nodiscard]] std::span<const AnimationSample> fx_graph_overrides(const Uuid& object) const noexcept;
  void set_fx_graph_overrides(std::shared_ptr<const FxGraphOverrides> overrides) noexcept {
    fx_graph_overrides_ = std::move(overrides);
  }
private:
  template <class Self, class F> static bool visit_indexed(Self& self, const Uuid& id, F& visit);
  // A const visit reads an overlay record in place of the stored one.
  template <class T> static const T& overlaid(const T& stored, const void* record) noexcept {
    return record ? *static_cast<const T*>(record) : stored;
  }
  template <class T> static T& overlaid(T& stored, const void*) noexcept { return stored; }
  template <class T> [[nodiscard]] auto& store_of() noexcept;
public:
  [[nodiscard]] const VectoObjectIntent *
  object_of(const Uuid &id) const noexcept;
  bool set_object_output(const Uuid& id, const GeneratedSelectionOutputs& selections,
                         GeometryOutput geometry);
  [[nodiscard]] bool contains_node(const Uuid &id) const noexcept;
  [[nodiscard]] std::optional<NodeKind>
  node_kind(const Uuid &id) const noexcept;
  [[nodiscard]] const ArtboardIntent *
  owning_artboard(const Uuid &node) const noexcept;
  [[nodiscard]] std::optional<Uuid> parent_of(const Uuid &node) const noexcept;
  [[nodiscard]] const std::vector<Uuid> *
  children_of(const Uuid &node) const noexcept;
  [[nodiscard]] const TransformIntent *
  transform_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::optional<Visibility>
  visibility_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::optional<LockScopes>
  locks_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::optional<bool> enabled_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::optional<double> opacity_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::optional<BlendMode> blend_mode_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::string_view name_of(const Uuid &node) const noexcept;
  [[nodiscard]] std::vector<Uuid> visible_order() const;
  [[nodiscard]] std::vector<Uuid>
  hierarchy_roots(const std::vector<Uuid> &ids) const;
  [[nodiscard]] std::optional<AffineTransform>
  world_matrix(const Uuid &node) const noexcept;
  // Sampled frames only; null or empty on authored documents (detail::FrameState).
  [[nodiscard]] const AffineTransform* rig_mapping(const Uuid &node) const noexcept;
  // A Bone's solved total length factor; nullopt on unsolved documents.
  [[nodiscard]] std::optional<double> rig_stretch(const Uuid &bone) const noexcept;
  // A 3-D node's evaluation-only Z offset in its input space (Landmark tags); 0 when none.
  [[nodiscard]] double rig_depth(const Uuid &node) const noexcept;
  [[nodiscard]] std::string_view alembic_diagnostic(const Uuid &proxy) const noexcept;
  [[nodiscard]] std::optional<TransformIntent>
  world_transform(const Uuid &node) const noexcept;
  [[nodiscard]] bool effective_visibility(const Uuid &node) const noexcept;
  [[nodiscard]] bool effective_lock(const Uuid &node,
                                    LockScope scope, bool for_children = false) const noexcept;
  // Protect Alpha for painting into a Paint Layer: set on the layer itself or on
  // the Drawing Layer whose drawing it is (which covers every cel).
  [[nodiscard]] bool paint_alpha_protected(const Uuid &paint_layer) const noexcept;

  // Rectangle conveniences: create_primitive(PrimitiveKind::rectangle, ...).
  [[nodiscard]] Uuid create_rectangle(Point center = {960.0, 540.0});
  [[nodiscard]] Uuid create_rectangle(const Uuid &artboard_id, Point center);
  [[nodiscard]] Uuid create_rectangle(const HierarchyTarget &target,
                                      TransformIntent transform = {});
  [[nodiscard]] Uuid create_text(const HierarchyTarget &target,
                                 TransformIntent transform = {});
  [[nodiscard]] Uuid create_group(const HierarchyTarget &target,
                                  TransformIntent transform = {},
                                  std::string name = "Null");
  [[nodiscard]] Uuid create_bend(const HierarchyTarget &target,
                                 TransformIntent transform = {},
                                 Point size = {320.0, 240.0});
  [[nodiscard]] Uuid create_deformer(DeformerKind kind,
                                     const HierarchyTarget &target,
                                     TransformIntent transform = {},
                                     Point size = {320.0, 240.0});
  [[nodiscard]] Uuid create_boolean(const HierarchyTarget &target,
                                    TransformIntent transform = {});
  [[nodiscard]] Uuid create_blend(const HierarchyTarget &target,
                                  TransformIntent transform = {});
  [[nodiscard]] Uuid create_generate_modifier(GenerateModifierKind kind,
                                              const HierarchyTarget &target,
                                              TransformIntent transform = {},
                                              Point size = {320.0, 240.0});
  [[nodiscard]] Uuid create_effector(EffectorKind kind,
                                     const HierarchyTarget &target,
                                     TransformIntent transform = {});
  [[nodiscard]] Uuid create_field(FieldKind kind, const HierarchyTarget &target,
                                  TransformIntent transform = {});
  [[nodiscard]] bool assign_effector(const Uuid &owner, const Uuid &effector,
                                     double strength = 1.0);
  [[nodiscard]] bool
  assign_field(const Uuid &owner, const Uuid &field,
               FieldBlendMode blend = FieldBlendMode::multiply,
               double strength = 1.0);
  // Replaces the Field layer list field_layers(owner) names, through its
  // owner's replace path so validation and the change log run. False when
  // the owner has no list or the replacement is rejected.
  [[nodiscard]] bool set_field_layers(const Uuid &owner,
                                      std::vector<FieldAssignment> layers);
  [[nodiscard]] Uuid create_primitive(PrimitiveKind kind,
                                      const HierarchyTarget &target,
                                      TransformIntent transform = {});
  // Creates authoritative editable-path intent. Empty and one-anchor contours
  // are valid so a Pen gesture never needs provisional evaluated geometry as
  // document truth.
  // Overloads instead of defaulted vectors: MSVC needs a defaulted by-value
  // std::vector's element type complete where the declaration is.
  [[nodiscard]] Uuid create_path(
      const HierarchyTarget &target, TransformIntent transform = {});
  [[nodiscard]] Uuid create_path(
      const HierarchyTarget &target, TransformIntent transform,
      std::vector<PathContourIntent> contours);
  [[nodiscard]] Uuid create_path(
      const HierarchyTarget &target, TransformIntent transform,
      std::vector<PathContourIntent> contours,
      std::vector<PathPressureKnot> pressure_profile);
  [[nodiscard]] Uuid create_point_cloud(const HierarchyTarget &target,
                                         TransformIntent transform = {});
  [[nodiscard]] Uuid create_instance(
      const Uuid &source, const HierarchyTarget &target,
      TransformIntent transform);
  [[nodiscard]] bool create_artboard_after(const Uuid &after, Uuid id,
                                           std::string name = {});
  [[nodiscard]] bool rename_artboard(const Uuid &id, std::string name);
  [[nodiscard]] bool reorder_artboard(const Uuid &id,
                                      std::size_t index) noexcept;
  [[nodiscard]] bool resize_artboard(const Uuid &id, double width,
                                     double height,
                                     ResizeAnchor anchor) noexcept;
  // Makes the artboard exactly `page` (a rectangle in its own space). The artwork stays
  // where it is on the canvas; base geometry and keys keep their values.
  [[nodiscard]] bool fit_artboard(const Uuid& id, Rect page);
  [[nodiscard]] bool erase_artboard(const Uuid &id) noexcept;
  [[nodiscard]] bool erase_nodes(const std::vector<Uuid> &roots) noexcept;
  [[nodiscard]] bool replace_artboard(ArtboardIntent replacement) noexcept;
  // Artboards per row of the artboard grid (artboard_grid.hpp); changing it lays the
  // artboards out again.
  [[nodiscard]] std::int32_t artboard_columns() const noexcept { return artboard_columns_; }
  [[nodiscard]] bool set_artboard_columns(std::int32_t columns) noexcept;
  [[nodiscard]] bool set_output_preset(const Uuid&, RasterExportPreset) noexcept;
  [[nodiscard]] bool set_artboard_background(const Uuid&, Color, bool transparent) noexcept;
  [[nodiscard]] bool set_artboard_seamless(const Uuid&, ArtboardSeamless) noexcept;
  [[nodiscard]] bool set_artboard_audio_output(const Uuid&, ArtboardAudioOutput);
  [[nodiscard]] std::uint64_t output_settings_revision() const noexcept;
  // Project choice from the overwrite confirmation: Overwrite renders replace existing
  // image-sequence files without asking again. Delivery metadata; never evaluated.
  [[nodiscard]] bool overwrite_sequences_without_asking() const noexcept {
    return overwrite_sequences_without_asking_;
  }
  [[nodiscard]] bool set_overwrite_sequences_without_asking(bool value) noexcept;
  [[nodiscard]] const ReferenceOrganization& reference_organization() const noexcept { return *reference_organization_; }
  [[nodiscard]] bool set_reference_organization(ReferenceOrganization);
  // Named saved selections (Selection › Save Selection). Project metadata like the
  // reference organization: no evaluation input changes.
  [[nodiscard]] const std::vector<SavedPixelSelection>& saved_pixel_selections() const noexcept {
    return saved_pixel_selections_.values();
  }
  [[nodiscard]] bool set_saved_pixel_selections(std::vector<SavedPixelSelection>);
  [[nodiscard]] bool replace_text(const Uuid &id,
                                  TextIntent replacement) noexcept;
  [[nodiscard]] bool
  replace_texts(std::vector<TextIntent> replacements) noexcept;
  [[nodiscard]] bool replace_group(const Uuid &id,
                                   GroupIntent replacement) noexcept;
  [[nodiscard]] Uuid create_layout(const HierarchyTarget&, TransformIntent = {});
  [[nodiscard]] bool set_layout_property(const Uuid&, std::string_view, const AnimationValue&);
  [[nodiscard]] bool transfer_layout_item(const Uuid& source, const Uuid& wrapper,
                                         Rect measurement, double frame, bool preserve_pose);
  [[nodiscard]] bool enroll_layout_item(const Uuid&);
  [[nodiscard]] bool replace_instance(const Uuid &id,
                                      InstanceIntent replacement) noexcept;
  [[nodiscard]] bool set_instance_sources(const std::vector<Uuid>& instances,
                                          const Uuid& source) noexcept;
  // Replaces an Instance's property overrides (INSTANCE-002); false when invalid.
  [[nodiscard]] bool set_instance_overrides(const Uuid& instance,
                                            std::vector<InstanceOverride> overrides);
  // Exchanges an Instance and its source's roles. The returned fresh ID is the
  // editable master at the former Instance location; the old source ID remains
  // stable and becomes an Instance that references it.
  [[nodiscard]] std::optional<Uuid>
  make_instance_master(const Uuid& instance, std::string* error = nullptr);
  [[nodiscard]] bool replace_bend(const Uuid &id,
                                  BendIntent replacement) noexcept;
  [[nodiscard]] bool
  replace_bends(std::vector<BendIntent> replacements) noexcept;
  [[nodiscard]] bool replace_boolean(const Uuid &id,
                                     BooleanIntent replacement) noexcept;
  [[nodiscard]] bool
  replace_booleans(std::vector<BooleanIntent> replacements) noexcept;
  [[nodiscard]] bool replace_blend(const Uuid &id,
                                   BlendIntent replacement) noexcept;
  [[nodiscard]] bool replace_blends(
      std::vector<BlendIntent> replacements) noexcept;
  [[nodiscard]] bool
  replace_generate_modifier(const Uuid &id,
                            GenerateModifierIntent replacement) noexcept;
  [[nodiscard]] bool replace_generate_modifiers(
      std::vector<GenerateModifierIntent> replacements) noexcept;
  [[nodiscard]] bool replace_effector(const Uuid &id,
                                      EffectorIntent replacement) noexcept;
  [[nodiscard]] bool
  replace_effectors(std::vector<EffectorIntent> replacements) noexcept;
  [[nodiscard]] bool replace_field(const Uuid &id,
                                   FieldIntent replacement) noexcept;
  [[nodiscard]] bool
  replace_fields(std::vector<FieldIntent> replacements) noexcept;
  [[nodiscard]] bool replace_sound(const Uuid &id, SoundObjectIntent replacement) noexcept;
  [[nodiscard]] bool replace_primitive(const Uuid &id,
                                       PrimitiveIntent replacement) noexcept;
  [[nodiscard]] bool
  replace_primitives(std::vector<PrimitiveIntent> replacements) noexcept;
  [[nodiscard]] bool replace_path(const Uuid &id,
                                  PathIntent replacement) noexcept;
  [[nodiscard]] bool replace_point_cloud(
      const Uuid &id, PointCloudIntent replacement) noexcept;
  [[nodiscard]] bool replace_point_cloud_points(
      const Uuid &id, std::vector<PointCloudPoint> points) noexcept;
  // Pressure is an independent authored channel. Updating it does not dirty
  // canonical path geometry or ordinary solid rendering.
  [[nodiscard]] bool replace_path_pressure(
      const Uuid& id, std::vector<PathPressureKnot> pressure_profile) noexcept;
  [[nodiscard]] bool replace_with_path(const Uuid &source,
                                       PathIntent replacement) noexcept;
  [[nodiscard]] bool replace_path_with_primitive(
      const Uuid& source, PrimitiveIntent replacement);
  [[nodiscard]] bool replace_parameter_batch(
      std::vector<TextIntent> texts,
      std::vector<GroupIntent> groups, std::vector<InstanceIntent> instances,
      std::vector<BendIntent> bends,
      std::vector<BooleanIntent> booleans,
      std::vector<PrimitiveIntent> primitives,
      std::vector<PathIntent> paths,
      std::vector<GenerateModifierIntent> generate_modifiers,
      std::vector<EffectorIntent> effectors,
      std::vector<FieldIntent> fields,
      std::vector<BlendIntent> blends,
      std::vector<ImageIntent> images,
      std::vector<PhysicsForceIntent> forces,
      std::vector<PointCloudIntent> point_clouds,
      std::vector<PointGeneratorIntent> point_generators,
      std::vector<PaintLayerIntent> paint_layers,
      std::vector<MaskObjectIntent> masks) noexcept;
  [[nodiscard]] bool rename_node(const Uuid &id, std::string name, std::string* error = nullptr);
  [[nodiscard]] bool replace_node_graphs(const Uuid&, std::vector<NodeGraphTag>, bool presentation_only = false);
  [[nodiscard]] const std::vector<NodeGraphTag>& node_groups() const noexcept;
  [[nodiscard]] const NodeGraphTag* find_node_group(const Uuid&) const noexcept;
  [[nodiscard]] bool replace_node_groups(std::vector<NodeGraphTag>, bool presentation_only = false);
  [[nodiscard]] bool replace_graph(const NodeGraphRef&, NodeGraphTag, bool presentation_only = false);
  // Flat O(objects) scan with no hierarchy walk; lets per-frame graph passes skip
  // graph_objects() when no stored object carries a node graph.
  [[nodiscard]] bool has_node_graphs() const noexcept;
  [[nodiscard]] std::optional<NodeGraphRef> transfer_node_graph(const NodeGraphRef&, const Uuid& destination, bool copy);
  [[nodiscard]] bool set_visibility(const std::vector<Uuid> &ids,
                                    Visibility value);
  [[nodiscard]] bool set_node_enabled(const std::vector<Uuid> &ids,
                                      bool enabled);
  [[nodiscard]] bool set_object_compositing(
      const std::vector<Uuid>& ids, std::optional<double> opacity,
      std::optional<BlendMode> blend_mode);
  [[nodiscard]] bool supports_child_clipping(const Uuid& id) const noexcept;
  [[nodiscard]] bool set_object_clipping(const Uuid& id,
      std::optional<bool> clip_children, std::optional<IgnoreClip> ignore_clip);
  [[nodiscard]] bool set_locks(const std::vector<Uuid> &ids, LockScopes value);
  // Marks objects as Fill Reference line art (VectoObjectIntent::fill_reference).
  [[nodiscard]] bool set_fill_reference(const std::vector<Uuid>& ids, bool value);
  [[nodiscard]] bool set_guide(const std::vector<Uuid>& ids, bool value);
  // Precision override (empty: Inherit) of each branch's offscreen work; repaints them.
  [[nodiscard]] bool set_object_precision(const std::vector<Uuid>& ids,
                                          std::optional<CompositingPrecision> value);
  // Effective precision of every object in a branch with a Precision override;
  // objects outside such branches use the document's compositing precision.
  [[nodiscard]] std::unordered_map<Uuid, CompositingPrecision> precision_overrides() const;

  // Slice 012 animation intent commands. All operations validate a candidate
  // first, preserve stable IDs, and enforce one key per integer frame.
  [[nodiscard]] bool set_timeline(double fps, std::int32_t playback_start,
                                  std::int32_t playback_end) noexcept;
  [[nodiscard]] bool set_artboard_timeline(const Uuid& artboard, double fps,
                                           std::int32_t playback_start,
                                           std::int32_t playback_end,
                                           std::optional<double> shutter_angle = std::nullopt) noexcept;
  // `check_rendering_colors` false defers the assembled 3D color check to a caller
  // staging several channels of one color, which checks the final candidate.
  [[nodiscard]] std::optional<TrackKeyRef> upsert_animation_key(
      const Uuid& owner, std::string property, double frame,
      AnimationValue value, AnimationInterpolation interpolation,
      std::optional<Uuid> requested_key = std::nullopt, bool check_rendering_colors = true);
  // Writes the stored value on this track, in whichever container holds it, without solving for
  // the composed result: curve and key editors.
  [[nodiscard]] std::optional<TrackKeyRef> upsert_stored_animation_key(
      const Uuid& track, double frame, AnimationValue value,
      AnimationInterpolation interpolation, std::optional<Uuid> requested_key = std::nullopt);
  // Writes Base whatever the record target: bakes, imports and structural document work.
  [[nodiscard]] std::optional<TrackKeyRef> upsert_base_animation_key(
      const Uuid& owner, std::string property, double frame, AnimationValue value,
      AnimationInterpolation interpolation, std::optional<Uuid> requested_key = std::nullopt,
      bool check_rendering_colors = true);
  // The selected layer when it holds this channel; nullptr writes Base.
  [[nodiscard]] const AnimationLayer* animation_layer_record_target(
      const Uuid& owner, std::string_view property) const noexcept;
  [[nodiscard]] std::optional<TrackKeyRef> insert_animation_key_preserving_curve(
      const Uuid& track, double frame);
  [[nodiscard]] bool delete_animation_track(const Uuid& track) noexcept;
  [[nodiscard]] bool set_animation_color_hue_route(const Uuid& track, ColorHueRoute route) noexcept;
  [[nodiscard]] bool set_animation_track_settings(const Uuid&, const AnimationTrackSettings&);
  [[nodiscard]] bool set_animation_track_enabled(const Uuid& track,
                                                  bool enabled) noexcept;
  [[nodiscard]] bool delete_animation_keys(
      const std::vector<TrackKeyRef>& keys) noexcept;
  [[nodiscard]] bool move_animation_keys(
      const std::vector<KeyMove>& moves, bool duplicate,
      std::vector<TrackKeyRef>* resulting_keys = nullptr);
  [[nodiscard]] bool set_animation_key_interpolation(
      const std::vector<TrackKeyRef>& keys,
      AnimationInterpolation interpolation) noexcept;
  // Copy complete authored track intent to a compatible address, renewing IDs.
  // A key offset merges only copied keys, preserving destination track settings
  // and unrelated key IDs. Occupied frames are replaced by fresh copied keys.
  [[nodiscard]] bool paste_animation_track(const AnimationTrack&, const AnimationPropertyAddress&,
      std::optional<double> key_offset = std::nullopt, std::vector<TrackKeyRef>* pasted_keys = nullptr,
      bool check_rendering_colors = true);
  [[nodiscard]] bool install_motion_bake(std::vector<AnimationTrack>, std::stop_token = {});
  [[nodiscard]] bool set_animation_motion_connection(TrackKeyRef, AnimationMotionConnection);
  [[nodiscard]] bool set_animation_procedures(const std::vector<TrackKeyRef>&,
      std::optional<AnimationProcedure>, bool departure = false);
  [[nodiscard]] bool edit_animation_keys(
      const std::vector<AnimationKeyEdit>& edits, bool duplicate = false,
      std::vector<TrackKeyRef>* resulting_keys = nullptr,
      const Document* gesture_baseline = nullptr);



#include "vecto/core/document_transfer_api.inc"
  [[nodiscard]] bool finite() const noexcept { return finite({}); }
  // `intrinsic_scope`: the only objects changed since a finite document. Checks of an object's own
  // values run for these only; every check that reads other objects still covers the whole document.
  [[nodiscard]] bool finite(std::stop_token stop, const std::unordered_set<Uuid>* intrinsic_scope = nullptr) const noexcept;
  [[nodiscard]] bool validation_required() const noexcept;
  [[nodiscard]] std::uint64_t mutation_revision() const noexcept;
  // The mutation revision of the last change that can alter rendered frames. Changes that only
  // editor overlays read (motion tracking data) advance mutation_revision() but keep it, so
  // cached playback frames survive them.
  [[nodiscard]] std::uint64_t render_revision() const noexcept;
  [[nodiscard]] std::uint64_t structural_revision() const noexcept;
  [[nodiscard]] const std::vector<Uuid> &last_changed_nodes() const noexcept;
  [[nodiscard]] bool last_change_affects_geometry() const noexcept;
  // While alive, object edits are recorded as rendered changes instead of first proving that
  // nothing reads the objects (unrendered_objects.hpp). That proof scans the whole document,
  // so bulk creation (SVG import) would repeat it per new Group. Rendered is always safe.
  class RenderedEditScope final {
   public:
    explicit RenderedEditScope(Document& document) noexcept
        : document_(document), previous_(document.rendered_edits_.active) {
      document.rendered_edits_.active = true;
    }
    ~RenderedEditScope() { document_.rendered_edits_.active = previous_; }
    RenderedEditScope(const RenderedEditScope&) = delete;
    RenderedEditScope& operator=(const RenderedEditScope&) = delete;

   private:
    Document& document_;
    bool previous_;
  };
  // Changes after `revision`, or nullopt when the bounded change log no longer covers it.
  [[nodiscard]] std::optional<RevisionChanges> changes_since(std::uint64_t revision) const;
  friend bool operator==(const Document &left, const Document &right) noexcept;

  [[nodiscard]] NodeId create_node(std::string name,
                                   std::optional<NodeId> parent = std::nullopt);
  [[nodiscard]] const NodeIntent *find(NodeId id) const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;

private:
  [[nodiscard]] bool move_animation_keys_impl(
      const std::vector<KeyMove>& moves, bool duplicate,
      std::vector<TrackKeyRef>* output, bool validate_curve_time);

  detail::CowVector<AttachmentRole> attachment_roles_;
  detail::CowVector<AttachmentTag> attachment_tags_;
  detail::CowVector<NodeGraphTag> node_groups_;
  friend class PhysicsFamily;
  friend class AttachmentFamily;
  friend class RasterFamily;
  friend class ColorFamily;
  friend class SwatchFamily;
  friend class DataFamily;
  friend class SurfaceMaterialFamily;
  friend class AppearanceFamily;
  friend class EffectFamily;
  friend class HierarchyFamily;
  friend class SolidFamily;
  friend class PlaneFamily;
  friend class AreaLightFamily;
  friend class Layer3DFamily;
  friend class ObjectConstraintFamily;
  friend class MotionTrackingFamily;
  friend class MaskFamily;
  friend class Spline3DFamily;
  friend class CustomPropertyFamily;
  friend class RigSymmetryFamily;
  friend class CharacterFamily;
  friend class CharacterTemplateFamily;
  friend class DocumentCodec;
  friend ActionResult decode_preset_default(std::string_view, Document&);
  friend std::optional<StyleDefinitionIntent> fx_graph_overridden_definition(const StyleDefinitionIntent&,
                                                                            std::span<const AnimationSample>);
  friend void publish_component_edit(Document&, Document, const std::vector<Uuid>&, bool);
  friend class RectangleEvaluator;
  friend class LayoutEvaluationScope;
  friend LayoutEvaluationCache* bound_layout_evaluation(const Document&) noexcept;
  friend void apply_physics_poses(Document&, const Document&, const std::vector<PhysicsPose>&, std::vector<Uuid>&);
  friend void apply_animation_samples(
      Document&, const std::vector<AnimationSample>&, std::uint64_t,
      const std::vector<Uuid>&);
  friend FrameDocument sampled_owners_at_frame(const Document&, double, std::span<const Uuid>);
  [[nodiscard]] std::vector<Uuid> *
  mutable_children(const HierarchyTarget &target) noexcept;
  [[nodiscard]] std::vector<Uuid> *mutable_children(const Uuid &node) noexcept;
  // Indexed stores change shape only through these, which keep index_ current.
  template <class T, detail::IndexedKind K> T& append(detail::IndexedStore<T, K>& store, T value) {
    return store.push_back(writable_index(), std::move(value));
  }
  template <class T, detail::IndexedKind K> void pop_back(detail::IndexedStore<T, K>& store) {
    store.pop_back(writable_index()); rebuild_stale_index();
  }
  template <class T, detail::IndexedKind K, class Predicate>
  std::size_t erase_where(detail::IndexedStore<T, K>& store, Predicate&& erase) {
    const auto count = store.erase_if(writable_index(), std::forward<Predicate>(erase));
    rebuild_stale_index(); return count;
  }
  template <class T, detail::IndexedKind K>
  [[nodiscard]] const T* indexed(const detail::IndexedStore<T, K>& store, const Uuid& id) const noexcept;
  detail::DocumentIndex& writable_index();
  void rebuild_stale_index();
  void rebuild_artboard_roots();
  // The attachment restrictions of attach() that depend only on the object and its parent,
  // so a multi-root move can refuse before detaching anything.
  [[nodiscard]] bool can_attach(const Uuid &id, const std::optional<Uuid> &parent) const noexcept;
  [[nodiscard]] bool attach(Uuid id, const HierarchyTarget &target) noexcept;
  void detach(const Uuid &id) noexcept;
  void record_change(std::vector<Uuid> nodes, bool structural, bool geometry, bool rendered) noexcept;
  void mark_changed(std::vector<Uuid> nodes, bool structural) noexcept;
  // An edit of the objects' own records: unrendered while nothing can read any of them
  // (unrendered_objects.hpp).
  void mark_object_changed(std::vector<Uuid> nodes, bool structural = false) noexcept;
  void mark_paint_changed(std::vector<Uuid> nodes) noexcept;
  void mark_unrendered_changed(std::vector<Uuid> nodes) noexcept;
  // An animation edit: when every edited track is a tracker channel (drawn only as the canvas
  // overlay) cached rendered frames stay valid; any other track keeps the ordinary rendered mark.
  void mark_animation_changed(std::vector<Uuid> owners, bool tracker_channels_only) noexcept;
  class ErasedIds;
  void erase_collected_nodes(std::vector<Uuid> &erased,
                             const ErasedIds &contains_id) noexcept;
#include "vecto/core/document_copy_state.inc"

  detail::IndexedStore<PhysicsForceIntent, detail::IndexedKind::physics_force> physics_forces_;
  detail::IndexedStore<PhysicsConstraintIntent, detail::IndexedKind::physics_constraint> physics_constraints_;
  detail::IndexedStore<MaskObjectIntent, detail::IndexedKind::mask> masks_;
  detail::IndexedStore<Spline3DIntent, detail::IndexedKind::spline_3d> splines_3d_;
  detail::CowVector<RopeIntent> ropes_;
  detail::CowVector<FluidIntent> fluids_;
  detail::CowVector<RigidBodyIntent> rigid_bodies_;
  detail::CowVector<SolidIntent> solids_;
  detail::CowVector<PlaneIntent> planes_;
  detail::CowVector<AreaLightIntent> area_lights_;
  detail::CowVector<Layer3DIntent> layers_3d_;
  detail::CowVector<ObjectConstraints> object_constraints_;
  detail::CowVector<CustomProperties> custom_properties_;
  detail::CowVector<RigSymmetryPair> rig_symmetry_;
  detail::CowVector<CharacterDefinition> characters_;
  detail::CowVector<CharacterTemplate> character_templates_;
  detail::CowVector<MotionTrackerIntent> motion_trackers_;
  detail::CowVector<PhysicsBakeIntent> physics_bakes_;
  detail::CowVector<PhysicsWorldIntent> physics_worlds_;
  Uuid id_;
  detail::CowVector<ArtboardIntent> artboards_;
  std::int32_t artboard_columns_{kDefaultArtboardColumns};
  // Places every artboard in its grid cell; their contents move with them.
  void arrange_artboards() noexcept;
  detail::IndexedStore<TextIntent, detail::IndexedKind::text> texts_;
  detail::IndexedStore<GroupIntent, detail::IndexedKind::group> groups_;
  detail::IndexedStore<InstanceIntent, detail::IndexedKind::instance> instances_;
  detail::IndexedStore<BendIntent, detail::IndexedKind::bend> bends_;
  detail::IndexedStore<BooleanIntent, detail::IndexedKind::boolean> booleans_;
  detail::IndexedStore<BlendIntent, detail::IndexedKind::blend> blends_;
  detail::IndexedStore<GenerateModifierIntent, detail::IndexedKind::generate_modifier> generate_modifiers_;
  detail::IndexedStore<EffectorIntent, detail::IndexedKind::effector> effectors_;
  detail::IndexedStore<FieldIntent, detail::IndexedKind::field> fields_;
  detail::IndexedStore<PrimitiveIntent, detail::IndexedKind::primitive> primitives_;
  detail::IndexedStore<PathIntent, detail::IndexedKind::path> paths_;
  detail::IndexedStore<ImageIntent, detail::IndexedKind::image> images_;
  detail::IndexedStore<PaintLayerIntent, detail::IndexedKind::paint_layer> paint_layers_;
  ColorProfile color_profile_{ColorProfile::srgb};
  detail::CowValue<ProofSetup> proof_setup_;
  detail::CowValue<IccProfileRef> cmyk_profile_;
  BlendModeSpace blend_mode_space_{BlendModeSpace::perceptual};
  CompositingPrecision compositing_precision_{CompositingPrecision::half};
  RenderingSpace rendering_space_{RenderingSpace::acescg};
  detail::IndexedStore<PointGeneratorIntent, detail::IndexedKind::point_generator> point_generators_;
  detail::IndexedStore<PointCloudIntent, detail::IndexedKind::point_cloud> point_clouds_;
  TimelineIntent timeline_;
  // Large explicit bakes share immutable tracks across history/evaluation snapshots.
  // Every document mutation detaches through mutable_animation_tracks().
  std::shared_ptr<std::vector<AnimationTrack>> animation_tracks_{
      std::make_shared<std::vector<AnimationTrack>>()};
  // Id/owner lookup for find_base_animation_track() and the compiled track
  // descriptors, built once per shared tracks version and shared by copies.
  // mutable_animation_tracks() drops it and marks
  // the lookup dirty (callers may still hold that reference), so lookups scan
  // until the document is next copied or moved. Direct animation_tracks_
  // assignments must call reset(false). Const lookups may run concurrently.
  struct AnimationTrackIndex;
  class AnimationTrackLookup {
  public:
    AnimationTrackLookup() = default;
    AnimationTrackLookup(const AnimationTrackLookup& other) noexcept;
    AnimationTrackLookup(AnimationTrackLookup&& other) noexcept
        : AnimationTrackLookup(std::as_const(other)) {}
    AnimationTrackLookup& operator=(const AnimationTrackLookup& other) noexcept;
    AnimationTrackLookup& operator=(AnimationTrackLookup&& other) noexcept {
      return *this = std::as_const(other);
    }
    ~AnimationTrackLookup() = default;
    // Null means "scan": dirty, stale or unbuildable.
    [[nodiscard]] const AnimationTrackIndex* get(
        const std::shared_ptr<std::vector<AnimationTrack>>& tracks) const noexcept;
    // As get(), without building the index.
    [[nodiscard]] const AnimationTrackIndex* built(
        const std::shared_ptr<std::vector<AnimationTrack>>& tracks) const noexcept;
    void reset(bool dirty) noexcept;
  private:
    mutable std::mutex mutex_;
    mutable std::shared_ptr<const AnimationTrackIndex> index_;
    mutable std::atomic<const AnimationTrackIndex*> ready_{nullptr};
    bool dirty_{};
  };
  AnimationTrackLookup animation_track_lookup_;
  // Shared and immutable, so a layerless document pays one null check per sample.
  std::shared_ptr<std::vector<AnimationLayer>> animation_layers_;
  [[nodiscard]] std::vector<AnimationLayer>& mutable_animation_layers();
  void prune_animation_layers() noexcept;
  [[nodiscard]] std::optional<TrackKeyRef> upsert_layer_key(
      const AnimationLayer&, const Uuid& owner, std::string property, double frame, AnimationValue value,
      AnimationInterpolation interpolation, std::optional<Uuid> requested_key, bool composed_target);
  void drop_unused_animation_layer_references() noexcept;
  // Shared and immutable like the layers; empty until a clip exists.
  std::shared_ptr<AnimationClipLibrary> animation_clips_;
  [[nodiscard]] AnimationClipLibrary& mutable_animation_clip_library();
  void prune_animation_clips() noexcept;
  [[nodiscard]] std::string place_animation_clip(AnimationClip clip, double start, Uuid* created);
  [[nodiscard]] std::optional<TrackKeyRef> upsert_source_key(
      const AnimationClip&, const Uuid& owner, std::string property, double frame, AnimationValue value,
      AnimationInterpolation interpolation, std::optional<Uuid> requested_key);
  [[nodiscard]] bool animation_key_id_in_use(const Uuid& key) const noexcept;
  // Base, layer and scene-time clip tracks for composed_read_animation_tracks(), built on first read.
  class ComposedAnimationTracks {
  public:
    ComposedAnimationTracks() = default;
    ComposedAnimationTracks(const ComposedAnimationTracks& other) noexcept;
    ComposedAnimationTracks(ComposedAnimationTracks&& other) noexcept
        : ComposedAnimationTracks(std::as_const(other)) {}
    ComposedAnimationTracks& operator=(const ComposedAnimationTracks& other) noexcept;
    ComposedAnimationTracks& operator=(ComposedAnimationTracks&& other) noexcept {
      return *this = std::as_const(other);
    }
    ~ComposedAnimationTracks() = default;
    [[nodiscard]] const std::vector<AnimationTrack>& get(
        const std::shared_ptr<std::vector<AnimationTrack>>& base,
        const std::shared_ptr<std::vector<AnimationLayer>>& layers,
        const std::shared_ptr<AnimationClipLibrary>& clips, const AnimationPlayedSources& played) const noexcept;
    void reset() noexcept;
  private:
    mutable std::mutex mutex_;
    mutable std::shared_ptr<const std::vector<AnimationTrack>> tracks_;
    mutable std::weak_ptr<std::vector<AnimationTrack>> base_;
    mutable std::weak_ptr<std::vector<AnimationLayer>> layers_;
    mutable std::weak_ptr<AnimationClipLibrary> clips_;
    mutable AnimationPlayedSources played_;
  };
  ComposedAnimationTracks composed_animation_tracks_;
  AnimationLayerView animation_layer_view_;
  // Snapshot only: authored values of layer-only channels, kept before samples overwrite them.
  std::vector<AnimationLayerReference> animation_layer_authored_values_;
  detail::IndexedStore<ObjectAppearanceIntent, detail::IndexedKind::appearance> appearances_;
  detail::CowVector<StyleTagIntent> style_tags_;
  detail::CowVector<StyleDefinitionIntent> style_definitions_;
  detail::CowVector<FxBranchSource> fx_branch_sources_;
  std::uint64_t output_settings_revision_{1}; // Nonvisual metadata; never invalidates evaluation.
  bool overwrite_sequences_without_asking_{};
  detail::CowValue<ReferenceOrganization> reference_organization_;
  detail::CowVector<SavedPixelSelection> saved_pixel_selections_;
  std::uint64_t mutation_revision_{1};
  std::uint64_t render_revision_{1};
  NodeReadsSlot node_reads_;  // not part of document equality
  // Set only by RenderedEditScope on this Document; copies never inherit it.
  struct RenderedEdits final {
    bool active{};
    RenderedEdits() = default;
    RenderedEdits(const RenderedEdits&) noexcept {}
    RenderedEdits& operator=(const RenderedEdits&) noexcept { return *this; }
  } rendered_edits_;
  friend struct NodeReadScan;
  std::uint64_t structural_revision_{1};
  std::vector<Uuid> last_changed_nodes_;
  bool last_change_affects_geometry_{true};
  DocumentChangeLog change_log_;  // not part of document equality
  std::uint64_t next_id_{1};
  detail::CowVector<NodeIntent> legacy_nodes_;
  // Shared by copies; null means empty. Only writable_index() writes it.
  std::shared_ptr<detail::DocumentIndex> index_;
  std::shared_ptr<const detail::NodeOverlay> node_overlay_;  // evaluation copies only
  std::shared_ptr<const FxGraphOverrides> fx_graph_overrides_;  // evaluation copies only; not part of equality
  std::shared_ptr<const detail::ArtboardRootIndex> artboard_roots_;  // shared by copies; null means scan
  detail::CowValue<DocumentSwatches> swatches_;
  detail::CowValue<DocumentSurfaceMaterials> surface_materials_;
  detail::CowVector<DataSourceIntent> data_sources_;  // document.data (data-sources.md 3.1)
  // Evaluation copies only: links were resolved by apply_animation_samples.
  bool swatch_links_resolved_{};
  detail::CowValue<detail::FrameState> frame_state_;
  detail::LayoutBinding layout_binding_;  // not part of document equality
  friend class ObjectConstraintMappings;  // the constraint pass writes the frame mappings and stretch
  friend void sample_alembic_references(Document&, double);
  friend void resolve_swatch_links(Document&);
  friend bool has_unresolved_swatch_links(const Document&) noexcept;
  bool validation_required_{};
};

// Duplicate ids exist only in invalid input; their other holders are scanned (last wins).
template <class T, detail::IndexedKind K>
const T* Document::indexed(const detail::IndexedStore<T, K>& store, const Uuid& id) const noexcept {
  if (!index_) return nullptr;
  if (node_overlay_)
    if (const auto* record = node_overlay_->find(id); record && record->kind == K)
      return static_cast<const T*>(record->value.get());
  const auto* entry = index_->object(id);
  if (entry && entry->kind == K) return &store[entry->position];
  if (!index_->duplicates()) return nullptr;
  const auto& values = store.values();
  for (auto value = values.rbegin(); value != values.rend(); ++value)
    if (value->id == id) return &*value;
  return nullptr;
}

inline Document& detail::DocumentFamilies::self() noexcept { return static_cast<Document&>(*this); }

} // namespace vecto::core

#include "vecto/core/document_node_access.hpp"
#include "vecto/core/frame_document.hpp"
