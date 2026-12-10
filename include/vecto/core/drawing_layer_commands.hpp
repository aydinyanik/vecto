#pragma once
// Drawing Layer commands: drawing layers and cels, exposures and timing, onion skin and trace ghosts,
// bones, rig chains and rig bakes, and drawing-session settings.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/game_character_intent.hpp"
#include "vecto/core/timeline_session.hpp"
#include "vecto/core/tool_session.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
enum class RigMirrorAxis : std::uint8_t { parent, selection };
enum class RigPreset : std::uint8_t { smooth_limb, structured_limb, tail, hair_strand, biped, quadruped, tentacles, face };
enum class RigBehavior : std::uint8_t { stretch, soft };
// Mirror Bones (session state): the mirror line is the world-vertical or -horizontal
// line through the root Bone's base or the artboard's centre; new partners are named
// with a side suffix or prefix (or keep the name).
struct RigMirrorSettings final {
  enum class Axis : std::uint8_t { vertical, horizontal } axis{Axis::vertical};
  enum class Center : std::uint8_t { root, artboard } center{Center::root};
  enum class Naming : std::uint8_t { suffix_space, suffix_dot, suffix_underscore, prefix_space, none } naming{
      Naming::suffix_space};
  friend bool operator==(const RigMirrorSettings&, const RigMirrorSettings&) = default;
};

// A Bone joint for Setup Mode placement: its tip, or the base of a Bone that is not
// joined to its parent's tip.
struct RigJoint final {
  Uuid bone;
  bool tip{};
  friend bool operator==(const RigJoint&, const RigJoint&) = default;
};
// The joint guide of a template fitted to artwork (rigging Stage 11d): joint labels
// shown in Setup Mode, and the artwork leaving Setup Mode offers to bind.
struct RigGuide final {
  struct Label final { RigJoint joint; std::string text; };
  Uuid rig;
  std::vector<Uuid> artwork;
  std::vector<Label> labels;
};

// Owned by Editor as `drawing_layers`; borrows the owning Editor, which outlives it.
class DrawingLayerCommands final {
 public:
  explicit DrawingLayerCommands(EditorCore& editor) noexcept : editor_(editor) {}
  DrawingLayerCommands(const DrawingLayerCommands&) = delete;
  DrawingLayerCommands& operator=(const DrawingLayerCommands&) = delete;
  // Drawing Layers (frame-by-frame cels). Commands act at the current frame on
  // the Drawing Layers owning the selection (the layer itself or any object in
  // one of its drawings); each command is one undo step.
  ActionResult create_drawing_layer(CreationMode mode = CreationMode::normal);
  // Rigging (two-bone chains). Each command is one undo step.
  ActionResult create_bone(CreationMode mode = CreationMode::normal);
  // Bone drawing (rig_bone_drawing.cpp). Each opens a transaction so the new Bone and
  // its drag are one undo step (cancel removes it); update_bone_extrude then aims and
  // sizes it at a world-space tip. begin_bone_draw (Objects › Rig › Bone): a Bone
  // inserted like create_bone(mode), its base at `world_base` (a child made at its
  // parent's tip keeps that base). begin_bone_extrude (Alt-drag from a joint or a
  // Bone): a child Bone of `parent` at its tip, or at its base with `at_base`.
  // With Mirror Bones on, a Bone that leaves the mirror line (rig_mirror_settings) gets
  // a mirrored partner across it (Bones under a mirrored pair follow their pair's side),
  // paired with it for live symmetry.
  // With Mirror Bones on, a drawn Bone's base within `snap` (world units) of the mirror
  // line lands on it, and a Bone starting on the line whose tip comes within `snap` of it
  // lies on it (and stays single).
  ActionResult begin_bone_draw(CreationMode mode, Point world_base, double snap = 0);
  ActionResult begin_bone_extrude(const Uuid& parent, bool at_base = false);
  ActionResult update_bone_extrude(Point world_tip, double snap = 0);
  // The world mirror line of `bone`'s rig (two points on it), shown while Mirror Bones is on.
  [[nodiscard]] std::optional<std::pair<Point, Point>> rig_mirror_line(const Uuid& bone) const;
  // Bone tools (rig_bone_drawing.cpp), each one undo step on the selected Bones.
  // Mirror: a mirrored partner across the mirror line for each selected Bone off it (with
  // `hierarchy`, for every Bone below them too), paired for live symmetry; a Bone with a
  // partner updates it. Divide: each Bone becomes two halves, the second a new child
  // carrying its children. Dissolve: each Bone goes, its children moving up to its parent
  // where they are; when it was joined on its parent's tip with Bones joined on its own,
  // the parent reaches its tip so the chain stays connected. Bindings that follow them
  // follow the new Bones and recapture. With Mirror Bones on, Divide and Dissolve
  // take the partners along and keep them paired; otherwise the edited side
  // leaves its pairs and the other side stays as it is.
  ActionResult mirror_selected_bones(bool hierarchy);
  ActionResult divide_selected_bones();
  ActionResult dissolve_selected_bones();
  // Makes the selected Bone the rig's root, reversing its direction and the parent
  // chain above it. Several selected Bones must lie on one chain: the deepest becomes
  // the root. Other branches keep their placement; Mirror Bones never chooses a
  // different root. Symmetry pairs remain only where the new parent spaces allow them.
  ActionResult reverse_selected_bone_chain();
  // Mirror Bones (session state, off by default): see begin_bone_draw. Duplicating one
  // side of a symmetric pair (`roots` copied as `copies`, in order, in `candidate`) then
  // also duplicates the other side and pairs the copies.
  void set_rig_mirror_bones(bool on) noexcept { rig_mirror_bones_ = on; }
  [[nodiscard]] bool rig_mirror_bones() const noexcept { return rig_mirror_bones_; }
  void set_rig_mirror_settings(RigMirrorSettings settings) noexcept { rig_mirror_settings_ = settings; }
  [[nodiscard]] const RigMirrorSettings& rig_mirror_settings() const noexcept { return rig_mirror_settings_; }
  void duplicate_rig_partners(Document& candidate, const std::vector<Uuid>& roots, const std::vector<Uuid>& copies) const;
  // Rig Setup Mode (rig_setup_editor.cpp). While on, Bones show without keys, poses,
  // constraint tags or bindings; their edits never key, an edited Bone's rest
  // follows it, and its children keep their canvas placement (a child Bone joined
  // at its tip stays joined). Leaving recaptures the Rig Bindings over edited Bones
  // as one undo step. Not saved and not an undo step itself.
  ActionResult set_rig_setup_mode(bool on);
  [[nodiscard]] bool rig_setup_mode() const noexcept;
  // Called by EditorCore::evaluate: mirror authored edits, then preserve Setup Mode
  // child placement on both sides, recording the completed edit as one baseline.
  void sync_rig_edits();
  // An IK Chain tag on `root` for the two-bone chain to its child Bone `end`
  // (ordinary Groups may sit between them); creates an End Target at the tip and
  // selects it.
  ActionResult add_rig_chain(const Uuid& root, const Uuid& end);
  // For the selected chain (its tag, Bones or targets).
  ActionResult add_bend_target();
  // Creates a Null for IK Chain tag `tag`'s End Target (on the chain tip, so the pose
  // holds) or Bend Target (beside the elbow on the side it bends to, never on it) and
  // assigns it, replacing any target there; one undo step, the selection stays.
  ActionResult create_ik_target(const Uuid& tag, bool bend);
  ActionResult remove_rig_chain();
  // Captures the selected Bones' Direct pose at this frame as their rest.
  ActionResult capture_bone_rest();
  // Animation-aware: active tracks and Auto Key receive keys at this frame.
  ActionResult reset_bone_pose();
  // Chains of the selection (IK Chain tags, else tags whose root, end bone or targets
  // are selected). Animation-aware, one undo step: Direct rotation/stretch take the
  // full IK pose; the End (and Bend) Target move to the Direct tip; switching
  // matches first, then sets the tag's Strength.
  ActionResult match_direct_to_target();
  ActionResult match_target_to_direct();
  ActionResult switch_rig_chain(bool to_target);
  ActionResult commit_rig_bake(struct RigBakeResult&& result);
  // Bake Deformation to Paths (prepare_rig_path_bake): installs the baked copies
  // and hides the bound artwork as one undo step.
  ActionResult commit_rig_path_bake(struct RigBakeResult&& result);
  // Flexible binding: a Rig Binding under each selected artwork follows the selected
  // Bones, captured at the displayed pose. A Bone route (one IK Bone expands to its
  // chain) binds with Curve Follow; other Bones, such as branches, bind Weighted
  // with automatic weights. `method` chooses it instead (Mesh captures the artwork).
  // With `hierarchy`, the selected Bones bring every Bone below them.
  ActionResult bind_to_bones(std::optional<RigBindingMethod> method = std::nullopt, bool hierarchy = false);
  // Mirror Rig (rigging Stage 11a): a mirrored copy of the selected rig parts (sharing
  // one parent) across the world-vertical line through the parent's pivot (the
  // artboard's centre at the top level) or through the selection's centre. Side names
  // swap (L/R, Left/Right); Bones stay proper rotations and leaf artwork flips; keys,
  // Bone rests and limits, Parent offsets, Poses and bindings follow. One undo step.
  ActionResult mirror_rig(RigMirrorAxis axis = RigMirrorAxis::parent);
  // Live symmetry (rigging Stage 11d, rig_symmetry_editor.cpp). Mirror Rig pairs each
  // copy with its original. Make Symmetric pairs the selected rig frames with their
  // L/R partners by name (their frames below follow by name or order) and mirrors the
  // first-selected side onto the other; Break Symmetry unpairs the selection and
  // everything under it. Each is one undo step.
  ActionResult make_symmetric();
  ActionResult break_symmetry();
  // Whether a selected object has a symmetric partner.
  [[nodiscard]] bool selection_symmetric() const;
  // Character Definitions (character_definition_editor.cpp; plan section 10.1), rig
  // setup that is never animated. Define Character gives `owner` a definition (empty,
  // or `initial`); Set replaces it after validation; Remove deletes it. Each is one
  // undo step labelled `label`.
  ActionResult define_character(const Uuid& owner, std::optional<CharacterDefinition> initial = std::nullopt);
  ActionResult set_character_definition(CharacterDefinition definition, const std::string& label);
  ActionResult remove_character_definition(const Uuid& owner);
  // Game Export (GAME-004, GAME-045 decision D10; game_character_editor.cpp): replaces the
  // export settings of the character defined on `owner`; refuses an object without a
  // Character Definition. One undo step ("Edit Game Export"); never keyed.
  ActionResult set_game_export(const Uuid& owner, GameCharacterIntent settings);
  // GAME-032 (game_character_skins_editor.cpp): Skins of the character defined on `owner`. New
  // Skin from Current records the drawing each of its Drawing Layers' Show drawing picks at the
  // current frame (the active Skin's drawings while one is set; layers on Follow Timing are left
  // out) as a Skin named "Skin" (numbered when taken), last in the list; refused when no layer
  // picks a drawing. Rename refuses an empty or taken name. Delete removes the Skin; Active Skin
  // keys that chose it then show None. One undo step each; never keyed.
  ActionResult new_game_character_skin(const Uuid& owner);
  ActionResult rename_game_character_skin(const Uuid& owner, const Uuid& skin, std::string name);
  ActionResult delete_game_character_skin(const Uuid& owner, const Uuid& skin);
  // The retarget pose (CharacterDefinition::retarget_pose), one undo step each.
  // Set from Current Pose stores the pose shown at the current frame (keys, Poses tags and
  // solved IK chains; not other constraint tags) where it differs from rest. Reset Rig to Retarget Pose puts the
  // rig's own values in the stored pose like Attributes edits (keys where tracks are active
  // or Auto Key is on). Use Rest Pose clears the stored pose; the rig does not move.
  ActionResult capture_retarget_pose(const Uuid& owner);
  ActionResult apply_retarget_pose(const Uuid& owner);
  ActionResult clear_retarget_pose(const Uuid& owner);
  // Character templates (character_template_editor.cpp; vecto/core/character_template.hpp),
  // saved in the document, one undo step each. Save reads `owner`'s definition with the
  // synonym list that gives its parts' meanings; Add (an Asset Library template) takes a
  // free name, `pattern`'s or the next numbered one, and a new ID. `added`, when given,
  // receives the ID the template was stored under.
  ActionResult save_character_template(const Uuid& owner, const std::string& name, const RigSynonyms& synonyms,
                                       Uuid* added = nullptr);
  ActionResult rename_character_template(const Uuid& id, const std::string& name);
  ActionResult remove_character_template(const Uuid& id);
  ActionResult add_character_template(CharacterTemplate pattern, Uuid* added = nullptr);
  // Mirror Posing (session state, off by default): paired transforms and their keys
  // also mirror outside Setup Mode.
  void set_rig_mirror_posing(bool on) noexcept { rig_mirror_posing_ = on; }
  [[nodiscard]] bool rig_mirror_posing() const noexcept { return rig_mirror_posing_; }
  // Joint placement (rigging Stage 11d, rig_joint_editor.cpp), in Setup Mode: the
  // visible Bones' tips and the bases not joined on a parent's tip. Moving a tip turns
  // and sizes its Bone (Bones joined there stay joined, their own tips in place); moving
  // a base keeps the Bone's tip and leaves its parent alone. begin opens the edit (one
  // undo step; cancelling it through the session discards it), update places the joint
  // at a world point.
  [[nodiscard]] std::vector<RigJoint> rig_joints() const;
  [[nodiscard]] std::optional<Point> rig_joint_world(const RigJoint&) const;
  ActionResult begin_rig_joint_move(const RigJoint& joint);
  ActionResult update_rig_joint_move(Point world);
  // Posing the joint at root Bone `root`'s tip: the root turns so its tip points at
  // `world` (lengths stay), the Bones joined at its tip keep their direction and its
  // other children their placement, so only the limbs there move with it (a shrug).
  // Ordinary edits of the Bones the active edit captured (Auto Key and active tracks key
  // them).
  ActionResult stream_rig_root_follow(const Uuid& root, Point world);
  // The joint guide of the last template fitted to artwork, while its rig exists.
  [[nodiscard]] const RigGuide* rig_guide() const noexcept;
  // Binds the guide's artwork to its rig's Bones (Bind to Bones) and ends the guide.
  ActionResult bind_rig_guide();
  void end_rig_guide() noexcept { rig_guide_.reset(); }
  // Pose library (rigging Stage 11b): applies the pose a library asset's Poses tag
  // holds to the selected objects and their descendants, matching objects by name
  // (left/right swapped when `mirrored`), as changes on their current values (keys
  // where tracks or Auto Key are on). Objects without a match are left alone. One undo step.
  ActionResult apply_library_pose(const Document& source, bool mirrored = false, double amount = 1);
  // Rig presets and templates (rigging Stage 11c): editable Bones, IK and Spring Chain
  // tags, controls and poses. A limb, tail or strand fits the selected artwork and binds
  // it (or, with Shift, hangs from the selected Bone's tip); templates sit at the
  // artboard's centre (Shift: inside the selected group). One undo step, plus Bind.
  ActionResult create_rig_preset(RigPreset preset, CreationMode mode = CreationMode::normal);
  // Compatible cel replacement (rigging Stage 11e): select the bound artwork, then the
  // new artwork (last). Its Rig Bindings move to the new artwork, which is captured at
  // the displayed pose; painted weights carry over when both share one placement (a
  // redrawn cel), part by part by name, else automatic weights fill in. The old artwork
  // is hidden, not deleted. One undo step.
  ActionResult replace_bound_artwork();
  // Behavior presets (rigging Stage 11c) on the selected rigs and everything under them:
  // Stretch Character lets IK Chains stretch to reach (up to 150%) with area-preserving
  // Bones; Soft Character smooths joints and turns on Delta Mush for Weighted bindings.
  // Authored values only (tracks stay); one undo step.
  ActionResult apply_rig_behavior(RigBehavior behavior);
  // Weight transfer: select the source bound artwork (or binding), then the target
  // (last). Both are Weighted over the same Bones and share one placement (the proven
  // mapping: weights live in the artwork's space); matching parts by name (or the only
  // part) take the source's painted weights and mush masks. One undo step.
  ActionResult transfer_rig_weights();
  // Recaptures the selected bindings (or those of selected artwork) at the displayed
  // pose. Weighted bindings keep their weights and weight parts that have none.
  ActionResult rebind_rig();
  // Recomputes the automatic weights of the selected Weighted bindings (or those of
  // selected artwork), or of one part of `binding` when `part` is given.
  ActionResult reset_rig_weights(const std::optional<std::pair<Uuid, Uuid>>& part = std::nullopt);
  // Copies each selected Weighted binding's weights from one side of its mirror line
  // onto the other (left to right on screen when `to_right`), Bones onto their partners.
  ActionResult mirror_rig_weights(bool to_right);
  // Weight painting, inside the stroke's transaction: replaces one part's weights.
  ActionResult stream_rig_weights(const Uuid& binding, struct RigPartWeights part, bool evaluate = true);
  // Exact assignment as one undo step: the `bone`-th Bone of `binding` gets `value`
  // over the whole part, or around the anchors of the part's Point Selection
  // `selection` (full inside radius * hardness, fading out at `radius`, in the
  // binding's space); the other Bones share the rest.
  ActionResult assign_rig_weights(const Uuid& binding, const Uuid& part, std::size_t bone, double value,
                                  const std::optional<Uuid>& selection = std::nullopt, double radius = 0,
                                  double hardness = 1);
  // Switches the selected bindings (or those of selected artwork) between Curve
  // Follow and Weighted, keeping their bind frames. Weighted gains automatic
  // weights when it has none; weights are kept while Curve Follow is used.
  ActionResult set_rig_binding_method(RigBindingMethod method);
  // The Bones `binding` follows, recaptured at the displayed pose: kept Bones keep their
  // influence, removed Bones lose their influence keys, a Weighted binding gets new
  // automatic weights and a Mesh binding keeps its captured artwork. Curve Follow needs
  // one parent-to-child route. One undo step.
  ActionResult set_rig_binding_bones(const Uuid& binding, std::vector<Uuid> bones);
  // Bone Influence: sets each (binding, Bone) pair's influence (0..1). An enabled
  // track or Auto Key keys it at the current frame; otherwise the base changes. One
  // undo step, or part of the open transaction.
  ActionResult set_rig_bone_influence(const std::vector<std::pair<Uuid, Uuid>>& binding_bones, double value);
  // Empty drawing with the template drawing's sublayer structure (Paint Layers
  // keep resolution/format), exposed from the current frame.
  ActionResult new_drawing_cel();
  // Independent copy of the exposed drawing; Paint Layer tiles stay shared copy-on-write.
  ActionResult duplicate_drawing_cel();
  // Adds a Color Paint Layer below each drawing's line art and marks the line
  // art Fill Reference (docs/features/fill.md); new cels copy the structure.
  ActionResult add_color_sublayers();
  // Clears the exposed drawing's content; every exposure of that drawing changes.
  ActionResult clear_drawing_cel();
  ActionResult insert_drawing_blank();
  ActionResult remove_drawing_assignment();
  // Exposes an existing drawing (Reuse/Replace): from the current frame to the end
  // of the covering exposure, or for the session exposure length in a gap.
  ActionResult expose_drawing(const Uuid& drawing);
  // The Xsheet's entry: Expose Drawing on one layer at `frame`, joining touching holds
  // of the same drawing. An empty `drawing` exposes a blank.
  ActionResult expose_drawing_at(const Uuid& layer, std::int32_t frame, const Uuid& drawing);
  // expose_drawing_at from the active transaction's starting document, so a whole
  // scrub is one undo step.
  ActionResult stream_drawing_at(const Uuid& layer, std::int32_t frame, const Uuid& drawing);
  // Joins the hold ending at `frame` with the one starting there when both show the same drawing.
  ActionResult merge_drawing_holds(const Uuid& layer, std::int32_t frame);
  // Lip-sync. Replaces `layer`'s mouth chart (nullopt removes it). Phonemes name
  // the layer's own drawings; the dialogue is an editorial audio clip or a Sound.
  ActionResult set_mouth_chart(const Uuid& layer, std::optional<MouthChart> chart);
  // Exposes phoneme `index`'s drawing at `frame` as Expose Drawing does, joining
  // a touching exposure of the same drawing so a repeated phoneme holds longer.
  ActionResult place_mouth_phoneme(const Uuid& layer, std::size_t index, std::int32_t frame);
  // Gives the covering exposure `frames` frames, rippling later exposures.
  ActionResult set_drawing_hold(std::int32_t frames);
  // Dope Sheet bar edits of `layer`'s exposure starting at `start`: move it by
  // `delta` frames, overwriting what it lands on (`copy` keeps the original, which
  // reuses the drawing there), or give it `frames` frames, rippling later exposures.
  ActionResult move_drawing_exposure(const Uuid& layer, std::int32_t start, std::int32_t delta, bool copy);
  ActionResult set_drawing_exposure_length(const Uuid& layer, std::int32_t start, std::int32_t frames);
  // Retimes every exposure of the layer in order, each lasting `frames` frames.
  ActionResult expose_drawings_on(std::int32_t frames);
  // Replaces a shared exposed drawing with an independent copy for this exposure.
  ActionResult make_drawing_unique();
  // Moves to the previous/next frame where a selected Drawing Layer changes drawing.
  ActionResult step_to_drawing(std::int32_t direction);
  [[nodiscard]] const DrawingSessionSettings& drawing_session() const noexcept;
  ActionResult set_drawing_session(const DrawingSessionSettings& settings);
  // Drawing Layers owning the selection, in selection order without duplicates.
  [[nodiscard]] std::vector<Uuid> selected_drawing_layers() const;
  // The Paint Layer a stroke on `selected` edits at the current frame: the
  // corresponding sublayer of the exposed drawing. Empty for blanks/gaps.
  [[nodiscard]] std::optional<Uuid> exposed_paint_target(const Uuid& selected) const;
  // Creates a cel inside the active paint transaction when the frame is blank
  // and Auto-create cel is on; cancellation/undo also removes the new cel.
  ActionResult prepare_drawing_paint(const Uuid& selected);
  // Whether `id` lies in a drawing exposed at the current frame (or in no drawing).
  [[nodiscard]] bool drawing_exposed(const Uuid& id) const;
  // Shared atomic Drawing Layer command over selected_drawing_layers(); `edit`
  // mutates the candidate and returns an error message or empty.
  ActionResult edit_drawing_layers(std::string label, const std::function<std::string(Document&, const Uuid&)>& edit,
                                   std::vector<Uuid> layers = {});
  // After a frame change, moves selected objects inside a no longer exposed
  // drawing to the corresponding sublayer of the exposed drawing.
  void follow_drawing_selection();
  // Dope Sheet timing (Stage 4a). Selected exposures share the timeline
  // selection with keys: moving, deleting and mirroring the selected keys also
  // moves, removes (leaving gaps) and reverses the selected exposures, as one
  // undo step. The commands below act on the rows of the selection only: the
  // Drawing Layers of selected exposures and the tracks of selected keys, or,
  // without them, the selected Drawing Layers and timeline tracks.
  ActionResult select_drawing_exposure(const DrawingExposureRef& exposure,
                                       SelectionGesture gesture = SelectionGesture::replace);
  // Inserts or deletes `frames` frames at the current frame, rippling later
  // exposures and keys of the selected rows. Deleted frames remove their keys.
  ActionResult insert_timeline_time(std::int32_t frames);
  ActionResult delete_timeline_time(std::int32_t frames);
  // Appends `count` copies of the selected keys and exposures after their
  // span, rippling later content of the selected rows.
  ActionResult repeat_timeline_selection(std::int32_t count);
  // Appends the selection reversed, without repeating its last drawing (or
  // last frame): 1 2 3 becomes 1 2 3 2 1.
  ActionResult ping_pong_timeline_selection();
  // Each selected exposure lasts `frames` frames, or changes by `delta` frames
  // (at least one), rippling later exposures of its layer. Keys keep their time.
  ActionResult retime_selected_exposures(std::int32_t frames);
  ActionResult resize_selected_exposures(std::int32_t delta);
  // Xsheet grip drag inside a key transaction: moves the selected cells (not keys) from the start
  // by `delta`; frames a block leaves go to the hold it touched, when one exists.
  ActionResult stream_roll_selected_exposures(std::int32_t delta);
  // Moves the end of the hold starting at `start` to `end`; the touching hold
  // after it gives or takes the frames, and a gap after it fills.
  ActionResult roll_hold_end(const Uuid& layer, std::int32_t start, std::int32_t end);
  // Removes the selected exposures; the touching hold before each block, if any, takes its frames.
  ActionResult close_selected_exposures();
  // Joins each selected exposure with touching holds of the same drawing.
  ActionResult join_selected_holds();
  // Turns the selected exposures into blanks.
  ActionResult blank_selected_exposures();
  // Holds each selected exposure until the next exposure after a gap.
  ActionResult fill_selected_gaps();
  // Exposes the drawings selected in the Object Manager, in selection order,
  // from the current frame on their Drawing Layer: each for `frames` frames,
  // the sequence `repeat` times, overwriting what was there.
  ActionResult expose_selected_drawings(std::int32_t frames, std::int32_t repeat = 1);
  // Vector drawing on a Drawing Layer (Pen, Pencil, Blob Brush, drawn shapes, text): with
  // the selection in a Drawing Layer and no perspective drawing plane, new artwork goes
  // into the drawing shown at the current frame: into the selected group inside it, else
  // the drawing when it is a Group. vector_drawing_parent names that parent, or the layer
  // itself when the frame shows a blank, a gap or a cel that is not a Group. Then, in the
  // tool's `candidate` and undo step, prepare_vector_target retargets: in a blank or gap
  // (with Auto-create Cel) the artwork itself becomes a new cel; an empty Paint Layer cel
  // is replaced by it; any other cel becomes a Group holding it and the artwork. After
  // creating, the tool calls place_vector_drawing to expose a new cel or finish the
  // replacement. Cels keep the layer's world placement. Refused on tween in-betweens.
  struct VectorCelSlot final {
    std::optional<Uuid> replaces;  // the empty Paint Layer cel the artwork takes over
    bool new_cel{};                // expose the artwork as a new cel at the current frame
  };
  [[nodiscard]] std::optional<Uuid> vector_drawing_parent() const;
  ActionResult prepare_vector_target(Document& candidate, HierarchyTarget& target, VectorCelSlot& slot) const;
  ActionResult place_vector_drawing(Document& candidate, const Uuid& created, const VectorCelSlot& slot) const;
  // Nodes moved or copied into a Drawing Layer become its drawings: each new direct child
  // `candidate` exposes nowhere is exposed like New Cel, one after another from the
  // current frame (`before` is the document the edit started from).
  ActionResult expose_new_drawings(Document& candidate, const Document& before) const;
  // Shape tweens (docs/features/shape-tween.md, drawing_tween_editor.cpp), each one undo
  // step. Create Tween gives each selected exposure whose next cel (of another drawing,
  // across any gap) is also selected a live tween into it; a lone selected exposure, or
  // without a selection the exposure at the current frame of each selected Drawing Layer,
  // tweens into its next cel, else the cel before it tweens into it. Remove Tween clears
  // the tweens of the selected exposures (or at the current frame).
  ActionResult create_drawing_tweens();
  ActionResult create_drawing_tween(const Uuid& layer, std::int32_t start);
  ActionResult remove_drawing_tweens();
  ActionResult copy_drawing_tween(const DrawingExposureRef& source);
  ActionResult paste_drawing_tweens(const std::vector<DrawingExposureRef>& targets);
  ActionResult link_drawing_tweens(const std::vector<DrawingExposureRef>& targets, std::optional<DrawingExposureRef> source);
  [[nodiscard]] bool has_tween_clipboard() const;
  // Multi-edits the tweens of the exposures `spans` (each holding one); an absent value
  // keeps each span's own. Inside an open transaction it streams without an undo step.
  ActionResult set_drawing_tweens(const std::vector<DrawingExposureRef>& spans, std::optional<double> ease_out,
                                  std::optional<double> ease_in, std::optional<std::int32_t> step);
  // The tween span `layer` shows around `frame`: the tweened exposure whose span (to key
  // cel B, gaps included) covers it, or the one ending at it (on key cel B). Spans whose
  // tween is broken are included.
  [[nodiscard]] std::optional<DrawingExposureRef> drawing_tween_span(const Uuid& layer, std::int32_t frame) const;
  // The Tween bar (editor state): opened on `layer` by clicking an in-between cell; it
  // shows match lines and onion ghosts of both key cels on that layer while open.
  void open_tween_bar(const Uuid& layer);
  void close_tween_bar();
  [[nodiscard]] std::optional<Uuid> tween_bar_layer() const noexcept;
  // Match lines of the Tween bar (editor display state, on by default).
  void set_tween_match_lines(bool shown) noexcept;
  [[nodiscard]] bool tween_match_lines() const noexcept;
  // True when `selected` belongs to a Drawing Layer showing a tween in-between at the
  // current frame: drawing tools refuse there instead of silently editing key cel A.
  [[nodiscard]] bool drawing_tween_inbetween(const Uuid& selected) const;
  // Light table (Stage 4b). Sets the role of the drawings of the selected
  // exposures, or else of the drawing exposed at the current frame on each
  // selected Drawing Layer; one undo step. Roles are labels, never animated.
  ActionResult set_drawing_role(DrawingRole role);
  // Shows or hides onion skin for the selected Drawing Layers (saved display setting).
  ActionResult set_drawing_layer_onion(bool enabled);
  // Pins (or unpins) the same target drawings as light-table ghosts; unpinning
  // without targets clears every pin. Pins are editor state.
  ActionResult pin_drawings(bool pin);
  // Shift-and-trace offsets (world space) of ghosted drawings: editor state,
  // never undone, saved or rendered to output. Updating them republishes the
  // scene without evaluation.
  [[nodiscard]] const std::vector<std::pair<Uuid, AffineTransform>>& onion_trace() const noexcept;
  void set_onion_trace(std::vector<std::pair<Uuid, AffineTransform>> offsets);
  // Ghosted drawings shift-and-trace acts on (the session's Trace Ghosts choice)
  // and the world-space centre of their current, traced bounds.
  [[nodiscard]] std::vector<Uuid> trace_ghost_targets() const;
  [[nodiscard]] std::optional<Point> trace_ghost_pivot(const std::vector<Uuid>& targets) const;
  // Mirrors the target ghosts left-right about their centre; false without ghosts.
  bool flip_trace_ghosts();
  // Scanned drawings and reference guides (Stage 12a, scan_drawing_editor.cpp).
  // A new Drawing Layer named `name` (ordinary insertion rules) of prepared Stream from
  // Disk scans, sized in pixels: one drawing per scan, in order, each holding its Image
  // "Scan" below an empty Paint Layer "Cleanup". Every scan fits the artboard at one
  // shared scale, centred. From the current frame each lasts `exposure` frames; with
  // `numbers` (one per scan, increasing) drawing i starts numbers[i] - numbers[0]
  // frames later and holds until the next. Selects the layer; one undo step.
  ActionResult import_scan_drawings(std::vector<ImageIntent> scans, std::string name, std::int32_t exposure,
                                    std::optional<std::vector<std::int32_t>> numbers = std::nullopt);
  // The streamed scan Images of `layer`'s drawings, in drawing order.
  [[nodiscard]] std::vector<Uuid> scan_images(const Uuid& layer) const;
  // Register Scans: sets each listed scan Image's transform and keeps `marks` on the
  // layer for the next run. One undo step.
  ActionResult apply_scan_registration(const Uuid& layer, const ScanRegistration& marks,
                                       const std::vector<std::pair<Uuid, TransformIntent>>& placements);
  // Guide: shown and editable on the canvas, left out of renders and exports. One undo step.
  ActionResult set_guides(const std::vector<Uuid>& ids, bool guide);
  // Drawing assets (Stage 12c, drawing_library_editor.cpp). Adds the drawings of the
  // Drawing Layer saved in `source` (a library asset's document, its `roots` first) to
  // the selected Drawing Layer with fresh IDs, and exposes their timing from the current
  // frame `repeat` times in a row (a cycle). `linked` reuses the drawings an earlier
  // insertion of the same `asset` added to this layer while they all remain. A mouth
  // chart comes along when the layer has none. One undo step.
  ActionResult insert_library_drawings(const Document& source, const std::vector<Uuid>& roots, const std::string& asset,
                                       std::int32_t repeat = 1, bool linked = true);
  // Timing takes (Stage 12b, drawing_take_editor.cpp) on the selected Drawing Layers. New
  // Take copies the timing in use into a new take named `name` (else "Take N") and uses
  // it; Switch Take uses the take named `name`; Rename and Delete act on the take in
  // use. Each is one undo step; the drawings are shared, Make Unique still separates one.
  ActionResult new_drawing_take(std::string name = {});
  ActionResult switch_drawing_take(const std::string& name);
  ActionResult rename_drawing_take(std::string name);
  ActionResult delete_drawing_take();
  // `layer`'s take names in order and the one in use; empty for a layer with one take.
  [[nodiscard]] std::pair<std::vector<std::string>, std::string> drawing_takes(const Uuid& layer) const;
  // Stage 4a timing helpers (drawing_timing_editor.cpp). `refusal` receives why a clip refuses the move.
  static std::optional<std::vector<DrawingExposureRef>> place_selected_exposures(Document& candidate,
      const Document& source, const std::vector<DrawingExposureRef>& refs, std::int64_t offset, bool mirror, bool copy,
      std::string* refusal = nullptr);
  [[nodiscard]] std::optional<std::pair<double, double>> timing_selection_span() const;
  ActionResult initialize_bones(Document& candidate, const std::vector<Uuid>& bones) const;
  ActionResult initialize_drawing_layers(Document& candidate, const std::vector<Uuid>& layers) const;
 private:
  // The playhead on a layer's editable sheet: the edited clip's own frame in Edit Source.
  [[nodiscard]] std::int32_t sheet_frame(const Document&, const Uuid& layer) const noexcept;
  ActionResult place_ik_target(const Uuid& tag, bool bend, bool select, std::string label);
  ActionResult commit_prepared_bake(struct RigBakeResult& result, std::string label);
  friend class Editor;
  friend class EditorCore;
  std::vector<Uuid> selected_rig_chains() const;  // IK Chain tag ids
  ActionResult apply_rig_match(const Uuid& tag, bool direct_to_target);
  void prune_exposure_selection();
  // expose_drawing_at under the caller's undo label.
  ActionResult expose_at(std::string label, const Uuid& layer, std::int32_t frame, const Uuid& drawing);
  ActionResult edit_timing(std::string label, const std::function<std::string(Document&,
      const std::vector<Uuid>& layers, const std::vector<Uuid>& tracks)>& edit);
  ActionResult copy_timeline_selection(std::string label, std::int32_t count, bool ping_pong);
  // Per layer: drawings of the selected exposures, else the drawing at the current frame.
  [[nodiscard]] std::vector<std::pair<Uuid, std::vector<Uuid>>> drawing_targets() const;
  ActionResult retime_exposures(std::string label, const std::function<std::int32_t(std::int32_t)>& length);
  EditorCore& editor_;
  // Setup Mode: the document on entry, and each Bone's and Bone child's authored
  // placement at the last sync.
  struct RigSetupRecord { AffineTransform world; TransformIntent local; double length{}; };
  std::optional<Document> rig_setup_entry_;
  std::unordered_map<Uuid, RigSetupRecord> rig_setup_records_;
  std::uint64_t rig_setup_restore_{};
  void record_rig_setup();
  void sync_rig_setup();
  void sync_rig_symmetry();
  // After a structural Bone edit (Divide, Dissolve, Reverse) on the session document:
  // Setup Mode and live symmetry start from the result rather than mirroring it.
  void settle_rig_structure();
  // Live symmetry: the paired state at the last sync, for the document and restore
  // generation it was recorded from.
  std::shared_ptr<struct RigSymmetryBaseline> rig_symmetry_baseline_;
  Uuid rig_symmetry_document_;
  std::uint64_t rig_symmetry_restore_{}, rig_symmetry_revision_{};
  bool rig_mirror_posing_{};
  bool rig_mirror_bones_{};
  RigMirrorSettings rig_mirror_settings_;
  // The mirrored partner of the Bone being drawn, while it has one.
  std::optional<Uuid> bone_draw_partner_;
  void mirror_drawn_bone(const Uuid& id);
  std::optional<RigJoint> rig_joint_move_;
  std::optional<RigGuide> rig_guide_;
};

}  // namespace vecto::core
