#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/camera_cleanup.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/source_frame.hpp"
#include "vecto/core/tracking_extent.hpp"
#include "vecto/core/tracking_surface.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/tracking_masks.hpp"
#include <cstdint>
#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <chrono>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <string_view>
#include <vector>
namespace vecto::core {
class Document;
class EditorCore;
struct EvaluatedScene;
struct MotionTrackerIntent;
enum class TrackingChannel : std::uint8_t;
struct TrackingFrameTable;
class TrackingJob;
class CameraTrackJob;
class DenseCloudJob;
struct CameraSolveSettings;
struct DenseCloudSettings;
class TrackingSurfaceKeys;
struct TrackingJobRequest;
struct ImageIntent;
class VideoFrameSource;
struct VideoIntent;
struct ImagePixels;
struct TrackingProgress;
struct TrackingExclusion;
struct TrackingTrackFacts;
struct PropertyLink;
enum class PropertyLinkMode : std::uint8_t;
enum class TrackLinkOutput : std::uint8_t;
enum class TrackSampleSpace : std::uint8_t;
struct TrackingFactsCache;
struct PointTrackIntent;
struct TrackRef;
// Source frame (and its decoded image domain) the published plate of `footage` shows.
// A resident full frame keeps this identity but not the pixels, so canvas chrome,
// placement and Track read it here, never from pixels.
[[nodiscard]] std::optional<SourcePlate> displayed_source_plate(const EvaluatedScene&, const Uuid& footage) noexcept;
[[nodiscard]] std::optional<SourceFrameId> displayed_source_frame(const EvaluatedScene&, const Uuid& footage) noexcept;
// A track's marker on the displayed frame, in source pixels.
struct TrackingMarkerView final {
  Uuid id;
  Point position;
  TrackingExtent pattern, search;
  Point attach; // attach point offset (sampled at the displayed time), source px
  bool lost{}; // a lost sample (or a held terminal loss)
  bool older{}; // a valid sample tracked before a later key on its path (valid until re-tracked)
  bool excluded{}; // excluded on this frame: stored so by a run, or the track's Enabled is off here (tracking_excluded)
  bool disabled{}; // Enabled is off at the displayed time, or the footage changed since tracking (dimmed)
  bool locked{};
  // A surface track: its settings and its corners on the displayed frame (position = their centre).
  std::shared_ptr<const SurfaceTrackSettings> surface{};
  SurfaceQuad corners{};
};
// Every visible track marker of the tracker on the displayed frame (cleared first). One
// frame lookup per tracker, then constant work per track; live job samples win. `exclusion`:
// the tracker's keyed Enabled (TrackingCommands::exclusion; null: no track has Enabled keys).
// `inputs`: the tracker's current analysis inputs (TrackingCommands::analysis_inputs; null: markers
// show older-than-key only).
void displayed_tracking_markers(const Document&, const EvaluatedScene&, const TrackingProgress&,
    const MotionTrackerIntent&, std::vector<TrackingMarkerView>&, const TrackingExclusion* exclusion = nullptr,
    const TrackingAnalysisInputs* inputs = nullptr);
[[nodiscard]] std::optional<TrackingMarkerView> displayed_tracking_marker(const Document&, const EvaluatedScene&,
    const TrackingProgress&, const MotionTrackerIntent&, Uuid track, const TrackingExclusion* exclusion = nullptr,
    const TrackingAnalysisInputs* inputs = nullptr);
// Whether a track can sit at `source_pixels` on a plate of `domain` (inside, away from the edge).
[[nodiscard]] bool tracking_position_usable(Point source_pixels, const SourceImageDomain& domain) noexcept;
// The boxes after dragging one edge: the half extent along `axis` (0 x, 1 y) of box 0 (pattern)
// or 1 (search) changes by `delta`, symmetric about the feature at `position` on a source of
// width x height. Whole pixels; the pattern stays inside the frame; the search box stays at
// least the pattern plus the margin (it grows with the pattern) and inside the frame as it grows.
// A growing edge never shrinks a box that already exceeds that frame limit here (multi-track
// drags: it keeps its size); `limited` tells that a growing extent stopped short of `delta`.
[[nodiscard]] std::pair<TrackingExtent, TrackingExtent> tracking_resized_boxes(TrackingExtent pattern, TrackingExtent search,
    int box, int axis, double delta, Point position, double width, double height, bool* limited = nullptr) noexcept;
// Status text for tracks a command skipped because they are locked (empty for none).
[[nodiscard]] std::string tracking_locked_text(std::size_t locked);
// A tracker whose saved camera solve another version wrote: the solve is dropped on load (a derived
// result) and has to be solved again (TRACK-004).
inline constexpr std::string_view kStaleSolveMessage =
    "The saved camera solve was written by an older version and was not loaded — run Solve Camera or Camera Track again";
class TrackingCommands final {
 public:
  explicit TrackingCommands(EditorCore&);
  ~TrackingCommands();
  [[nodiscard]] bool available() const;
  [[nodiscard]] std::string unavailable_reason() const;
  ActionResult create(Uuid footage, CreationMode = CreationMode::normal);
  // Point mode: each click on the footage adds a new track until disarmed.
  ActionResult arm(Uuid footage, CreationMode = CreationMode::normal);
  void status(std::string message);
  // Status line for a tracker: a current job/command message, else derived from the
  // document. One track in scope (the selection, else all) reads as that track.
  [[nodiscard]] std::string status_text(Uuid tracker) const;
  // The consumers' Enabled rule for the tracker's tracks (spec 4.3): their keyed Enabled on the
  // footage's source frames, memoized per document state (the same object while it is unchanged).
  [[nodiscard]] std::shared_ptr<const TrackingExclusion> exclusion(Uuid tracker) const;
  // A track's counts under that rule (valid, lost, excluded, older), memoized per track content:
  // a refresh never decodes samples again. The reference lives until the next call.
  [[nodiscard]] const TrackingTrackFacts& track_facts(const MotionTrackerIntent&, const PointTrackIntent&) const;
  void disarm();
  [[nodiscard]] std::optional<Uuid> armed_footage() const noexcept { return armed_; }
  [[nodiscard]] Uuid armed_tracker() const noexcept { return armed_tracker_; }
  // Adds a track ("Point N") on the plate displayed by the current frame and selects it.
  ActionResult place(Point source_pixels);
  ActionResult place(Point source_pixels, const SourcePlate& displayed);
  // Corrections: each listed track's position on the displayed frame becomes a manual key
  // (and its sample there). Every other sample stays valid; those tracked before the key on
  // its path read as older than key until a run re-produces them. Locked tracks are skipped.
  // One undo step.
  ActionResult correct(Uuid tracker, const std::vector<std::pair<Uuid, Point>>& positions);
  ActionResult correct(Uuid tracker, const std::vector<std::pair<Uuid, Point>>& positions, const SourcePlate& displayed);
  // Animatable Enabled (tracking.track.<id>.enabled, Step): keys the current frame when Auto
  // Key is on or the track is animated (an enabled animation track), else edits the base. Locked
  // tracks are skipped (named in the status; all locked: refused). One undo step.
  ActionResult set_enabled(Uuid tracker, const std::vector<Uuid>& tracks, bool enabled);
  // Sets an Enabled key at the playhead (its shown value) on each listed track (the list's
  // Alt-click). A locked track's Enabled is never changed: locked tracks are skipped and named in
  // the status; all locked is refused with that message. One undo step.
  ActionResult key_enabled(Uuid tracker, const std::vector<Uuid>& tracks);
  // Structural lock: Track/Retrack skip locked tracks; drags, box/attach/Enabled/Key Smooth edits
  // and keys and deletion refuse them. One undo step.
  ActionResult set_locked(Uuid tracker, const std::vector<Uuid>& tracks, bool locked);
  // Key Smooth frames (0..kTrackingKeySmoothMax), a job setting for the next run. One undo step,
  // or the open edit transaction's.
  ActionResult set_key_smooth(Uuid tracker, const std::vector<Uuid>& tracks, int frames);
  // One track takes `name`; several take "name 1".."name N" in list order.
  ActionResult rename(Uuid tracker, const std::vector<Uuid>& tracks, const std::string& name);
  ActionResult erase(Uuid tracker, const std::vector<Uuid>& tracks);
  // Transient track selection by stable ID: not authored, not undoable, never dirties.
  // After any document change (edit, undo/redo, open) it holds only live tracks.
  [[nodiscard]] const std::vector<Uuid>& selected_tracks(Uuid tracker) const;
  [[nodiscard]] bool track_selected(Uuid tracker, Uuid track) const;
  void select_tracks(Uuid tracker, std::vector<Uuid>);
  [[nodiscard]] std::uint64_t selection_revision() const;
  // Tracks a Track Forward/Backward/Step acts on: the selected unlocked tracks whose Enabled is
  // on at the playhead, else all such tracks. `locked` counts skipped locked tracks. `any_frame`
  // (Retrack): Enabled is not checked here; each interval's start frame decides.
  // `at`: the timeline frame Enabled is read on (default: the playhead).
  [[nodiscard]] std::vector<Uuid> run_tracks(Uuid tracker, std::size_t* locked = nullptr, bool any_frame = false,
      std::optional<double> at = std::nullopt) const;
  // A selected track lost at the displayed frame resumes from its last valid frame, so the
  // loss is first relocalised (reacquisition) before the run continues or stops.
  ActionResult start(Uuid tracker, int direction = 1, bool single_step = false);
  // Automation (API-028): Track Forward (`to` >= `from`) or Backward from timeline frame `from` instead of the
  // playhead, ending at `to` instead of the playback range end (both inside the playback range). `shown` is the
  // source frame `from` displays (an exact decode), used instead of the published canvas frame.
  struct RunRange final { int from{}, to{}; SourceFrameId shown; };
  ActionResult start(Uuid tracker, const RunRange& range);
  void stop();
  // Surface Track (spec 4.8; tracking_surface_commands.cpp). Surface mode: the next four clicks on
  // the footage pick a new surface's corners (top-left, top-right, bottom-right, bottom-left; they
  // may lie outside the frame or on featureless areas, all on one displayed frame). The fourth adds
  // the surface ("Surface N", a key with those corners, the default region) and selects it; the
  // mode stays on for the next surface until disarmed. place() routes clicks here in surface mode.
  ActionResult arm_surface(Uuid footage, CreationMode = CreationMode::normal);
  [[nodiscard]] bool surface_armed() const noexcept { return armed_.has_value() && surface_mode_; }
  [[nodiscard]] const std::vector<Point>& surface_picks() const noexcept { return picks_; }
  [[nodiscard]] const SourceFrameId& surface_picks_frame() const noexcept { return picks_frame_; }
  // The picks belong to one displayed frame and the armed tracker: a different displayed frame
  // clears them (the prompt asks for the first corner again) and selecting anything but the armed
  // tracker ends Surface mode. Runs on every poll(); returns whether anything changed.
  bool sync_surface_picks();
  ActionResult pick_surface_corner(Point source_pixels, const SourcePlate& displayed);
  // Surface keys: each listed surface's corners on the displayed frame become a key (literal key
  // model, as point corrections). One undo step.
  struct SurfaceKey final { Uuid track; SurfaceQuad corners; };
  ActionResult key_surfaces(Uuid tracker, const std::vector<SurfaceKey>&);
  ActionResult key_surfaces(Uuid tracker, const std::vector<SurfaceKey>&, const SourcePlate& displayed);
  // Region, exclusion and motion model: job settings for the next run (accepted samples stay
  // valid), surface UV polygons. Point tracks in the list are skipped (named in the status). One
  // undo step, or the open edit transaction's.
  struct SurfaceEdit final {
    Uuid track;
    std::optional<std::vector<Point>> region, exclusion;
    std::optional<SurfaceMotionModel> model;
  };
  ActionResult edit_surfaces(Uuid tracker, const std::vector<SurfaceEdit>&, const std::string& label);
  // Reference Shape: the region (or the exclusion) of each listed surface becomes the outline of
  // `shape` as shown now, mapped into that surface's UV on the displayed frame (a copy: the region
  // stays editable and later shape edits do not change it). One undo step.
  ActionResult surface_region_from_shape(Uuid tracker, const std::vector<Uuid>& tracks, Uuid shape, bool exclusion);
  // The interior grid on surface overlays (transient view option).
  bool surface_grid{true};
  // Pattern/search boxes are job settings for the next run: accepted samples stay valid. Each
  // listed track takes its own (validated, clamped) boxes. One undo step.
  struct BoxEdit final { Uuid track; TrackingExtent pattern, search; };
  ActionResult set_boxes(Uuid tracker, const std::vector<BoxEdit>&);
  // Attach offsets (animatable tracking.track.<id>.attach.x/y): an enabled track keys the
  // current frame, Auto Key creates one, otherwise (or on a disabled track) the base value
  // changes. One undo step, or the open edit transaction's.
  struct AttachEdit final { Uuid track; int axis{}; double value{}; };
  ActionResult edit_attach(Uuid tracker, const std::vector<AttachEdit>&, const std::string& label = "Edit Attach Offset");
  // Moves the playhead to the timeline frame showing the track's first lost frame (else its
  // first sample older than a key), or (go_to_loss) the start of the loss its marker shows.
  ActionResult go_to_problem(Uuid tracker, Uuid track);
  ActionResult go_to_loss(Uuid tracker, Uuid track);
  // Retrack: for the selected (else every unlocked) track, re-runs only its lost and older-than-key
  // intervals from its keys (up to the next key; keys on frames where Enabled is off start
  // nothing), in one job and one undo step.
  ActionResult retrack(Uuid tracker);
  bool poll(bool allow_follow = true); // UI thread: accepts matching completed prefixes, coalesces progress
  // Camera Track (TRACK-003 T3a-1; camera_track_commands.cpp, spec 4.9, 11.3-11.5): one background job
  // over the playback range that detects and tracks automatic features, then solves the camera with
  // the tracker's solve settings. Accepting it is one undo step: the automatic tracks are replaced
  // (manual tracks never change), the revisioned solve is accepted and, for a camera or rotation-only
  // result, a Solved Camera (a native camera driven by the solve through its graph) is created once.
  // Solve re-solves the tracker's current tracks without decoding. A result whose tracker changed
  // meanwhile is discarded. Stop keeps the tracked automatic tracks (unsolved).
  ActionResult camera_track(Uuid tracker);
  // `refine`: this run starts from the accepted solve whatever the Mode (the Solve Errors dialog's Refine; the
  // settings are not changed, so the accepted result is the one undo step).
  ActionResult solve_camera(Uuid tracker, bool refine = false);
  [[nodiscard]] bool camera_running() const noexcept { return camera_job_ != nullptr; }
  // Structural job settings (mode, features per frame, distortion estimation). One undo step.
  ActionResult set_solve_settings(Uuid tracker, const CameraSolveSettings&);
  // The settings and Auto Masks (tracking_masks.hpp) together, one undo step. Auto Masks is an analysis
  // input of every run of the tracker (structural, never animated); editing it makes results older.
  ActionResult set_solve_settings(Uuid tracker, const CameraSolveSettings&, TrackingAutoMasks);
  // The accepted solve's summary line (outcome and diagnostics; "outdated" when the tracks it solved
  // changed since), or the running job's progress; kStaleSolveMessage when a saved solve of another
  // version was dropped on load (MotionTrackerIntent::stale_solve); empty when never solved.
  [[nodiscard]] std::string solve_status(Uuid tracker) const;
  // How to get the solved lens onto a Solved Camera made before the lens sockets (empty: nothing to do).
  [[nodiscard]] std::string lens_link_hint(Uuid tracker) const;
  // The camera object a Solved Camera graph drives from this tracker's solve (empty: none).
  [[nodiscard]] Uuid solved_camera(Uuid tracker) const;
  // Repair (TRACK-003 T3a-2; camera_track_cleanup.cpp, spec 11.5). Clean Up: the plan's frames get
  // Enabled off (Step keys on the timeline frames showing them; nondestructive), its automatic tracks
  // are deleted with their channel animation (linked or corrected ones are disabled instead), manual
  // and corrected tracks are left on unless included, locked tracks are skipped; one undo step.
  // Refused while the solve is outdated. The inputs are decoded once per dialog (scrubbing re-plans
  // them); the preview is the same plan for the dialog's counts.
  ActionResult clean_up_camera_tracks(Uuid tracker, const CameraCleanupSettings&);
  [[nodiscard]] std::shared_ptr<const CameraCleanupInputs> camera_cleanup_inputs(Uuid tracker) const;
  [[nodiscard]] CameraCleanupPlan camera_cleanup_preview(Uuid tracker, const CameraCleanupSettings&) const;
  // Whether what the accepted solve read changed since (its inputs digest): the status's "Outdated".
  // Memoized per document state like solve_status (cheap on every inspector refresh).
  [[nodiscard]] bool camera_solve_outdated(Uuid tracker) const;
  // Deletes the tracker's automatic tracks except linked and corrected ones (named in the status). One undo step.
  ActionResult delete_automatic_tracks(Uuid tracker);
  // Automatic tracks become manual: Camera Track re-runs and Delete Automatic Tracks keep them, and
  // they weigh as manual tracks in the solve. One undo step.
  ActionResult make_manual(Uuid tracker, const std::vector<Uuid>& tracks);
  // The landmark point cloud of the tracker's accepted solve (a view overlay; transient, not authored).
  bool show_point_cloud{true};
  // Error inspector (TRACK-004 T4c; camera_track_repair.cpp, spec 11.5). The listed tracks' observations on
  // the solved source frame `pts` get Enabled off through Clean Up's keying (Step keys on the timeline frames
  // showing them; samples untouched); locked tracks are skipped and named; one undo step. Allowed while the
  // solve is outdated: repairs accumulate until the next Solve (Refine). The extent:
  //   - observation: that frame only;
  //   - bad_run: from that frame in both directions, the contiguous run of the track's solved observations above
  //     the solve's high-error threshold (a track whose observation there is not above it is left alone);
  //   - to_end: from that frame through the track's last valid sample.
  enum class DisableExtent : std::uint8_t { observation, bad_run, to_end };
  ActionResult disable_observations(Uuid tracker, const std::vector<Uuid>& tracks, std::int64_t pts, DisableExtent);
  // The playhead on the timeline frame showing the solved source frame `pts` (nearest the playhead).
  ActionResult go_to_solved_frame(Uuid tracker, std::int64_t pts);
  // Per camera of the accepted solve: the first timeline frame showing it (-1: none).
  [[nodiscard]] std::vector<std::int32_t> solved_timeline_frames(Uuid tracker) const;
  // The residual overlay: each solved observation's residual on the displayed frame, and the residual heat
  // over the plate (view state like the point cloud; transient, not authored).
  bool show_residuals{false}, show_residual_heat{false};
  // Scene alignment and placement (TRACK-003 T3b; camera_scene_commands.cpp, camera_scene_placement.cpp;
  // spec 4.9 steps 5-11, 11.3, camera_scene.hpp). Each command is one undo step; alignment is the
  // tracker's structural scene intent (the picked landmarks), never animated and never baked into
  // the solve, its cameras or its observations.
  ActionResult set_scene_ground(Uuid tracker, Uuid origin, Uuid axis, Uuid plane);
  ActionResult set_scene_directions(Uuid tracker, Uuid up, Uuid forward);
  ActionResult set_scene_origin(Uuid tracker, Uuid origin);
  ActionResult set_known_distance(Uuid tracker, Uuid a, Uuid b, double distance);
  // The known distance's value (the pair stays): one undo step, or the open edit transaction's.
  ActionResult set_scene_distance(Uuid tracker, double distance);
  ActionResult reset_scene_alignment(Uuid tracker);
  // The picks of an alignment or placement in progress (transient UI state; the canvas feeds it with
  // point cloud picks, Escape or another selection cancels it). The last pick runs the command:
  // Set Ground / Origin = origin, X direction, ground landmark (rotation-only: Up, Forward); Set
  // Origin Here = one landmark; Known Distance = two landmarks, then the distance (confirm_known_distance);
  // Place on Landmark = one landmark; Place on Ground = one plate point.
  enum class ScenePickKind : std::uint8_t { none, ground, directions, origin, distance, place_landmark, place_ground };
  struct ScenePick final {
    ScenePickKind kind{ScenePickKind::none};
    Uuid tracker;
    std::vector<Uuid> picks;    // landmarks picked so far (their tracks)
    std::vector<Uuid> objects;  // placement: the artwork to place
  };
  ActionResult begin_scene_pick(Uuid tracker, ScenePickKind, std::vector<Uuid> objects = {});
  ActionResult pick_scene_landmark(Uuid track);
  ActionResult pick_scene_point(Point source);
  ActionResult confirm_known_distance(double distance);
  void cancel_scene_pick();
  [[nodiscard]] const ScenePick& scene_pick() const noexcept { return scene_pick_; }
  [[nodiscard]] std::string scene_pick_prompt() const;
  // The distance of the picked (or the accepted known-distance) landmark pair in the aligned scene, px.
  [[nodiscard]] std::optional<double> scene_pair_distance(Uuid tracker) const;
  // The alignment's one-line state ("Ground: Point 3, Point 7, Point 9 · 2 m known", notes), or empty.
  [[nodiscard]] std::string scene_status(Uuid tracker) const;
  // Placement: the artwork becomes a 3-D card group in the tracker's aligned scene (one undo step):
  // wrapped in a "Scene Placement" Group (3D on) at the scene origin, on a landmark (a Landmark tag
  // follows it) or on the aligned ground at a plate point, facing the camera, and drawn through the
  // Solved Camera (made the artboard's output camera if it is not). `source`: the ground pick (source px).
  enum class ScenePlacement : std::uint8_t { origin, landmark, ground };
  ActionResult place_in_scene(Uuid tracker, const std::vector<Uuid>& objects, ScenePlacement, Uuid track = {},
                              std::optional<Point> source = std::nullopt);
  // The tracker placement uses for `objects`' artboard: the one whose Solved Camera is the output
  // camera, else the first with a published solve; empty when none.
  [[nodiscard]] Uuid scene_tracker(const std::vector<Uuid>& objects) const;
  // Dense Point Cloud (TRACK-005; dense_cloud_commands.cpp, dense_cloud_job.hpp; spec 4.12): one
  // background job on the tracking lane that measures the surfaces the solved camera saw and writes
  // them as a Gaussian Splat capture into the saved document's Bakes folder. It is the single running
  // analysis (progress(), stop() and poll() cover it). Refused without a solve, for an outcome other
  // than camera and depth, and for an unsaved document. The result is accepted only while the
  // document, the tracker, its solve snapshot and its scene alignment are the ones it was launched
  // with; Stop accepts nothing.
  ActionResult dense_point_cloud(Uuid tracker);
  // Whether a Dense Point Cloud runs: reconstructing, or written and waiting for its placement.
  [[nodiscard]] bool dense_running() const noexcept;
  // The job's settings on the tracker (Density, Min Angle): analysis inputs like the solve's Mode,
  // never animated and no input of the solve. One undo step, or the open edit transaction's.
  ActionResult set_dense_cloud_settings(Uuid tracker, const DenseCloudSettings&);
  // The 3D Layer the tracker's new 3-D content goes into (the Solved Camera, Dense Point Clouds, new
  // Cards): a 3D Layer of the tracker's artboard, or empty for the artboard's own (made when missing).
  // One undo step; content that exists already stays where it is.
  ActionResult set_layer_3d(Uuid tracker, Uuid layer);
  // The finished job's hand-over to the desktop, which owns the capture decode (its link job):
  // `dense_cloud_file` is the written capture while it waits to be read (none otherwise); the desktop
  // reads it and calls `place_dense_cloud` with the prepared Gaussian Splat and its published
  // pixels, or `fail_dense_cloud` with the reader's error. Placing is the one "Dense Point Cloud"
  // undo step: a Gaussian Splat named "Point Cloud" in the tracker's artboard, linked relative to
  // the document, selected, its own space the artboard's 3-D space (identity placement, compensated
  // for the 3D Layer it joins); the Solved Camera becomes the output camera where the artboard has
  // none. A refusal that leaves the capture waiting (an open edit) is tried again by the caller.
  [[nodiscard]] std::optional<std::filesystem::path> dense_cloud_file() const;
  ActionResult place_dense_cloud(ImageIntent capture, std::shared_ptr<const ImagePixels> pixels);
  void fail_dense_cloud(const std::string& message);
  // The last accepted Camera Track / Solve run's phases (diagnostics): seconds decoding, tracking,
  // detecting and solving; frames analysed and features tracked over all frames.
  struct CameraTiming final { double decode{}, track{}, detect{}, solve{}; std::size_t frames{}, features{}; };
  [[nodiscard]] const CameraTiming& camera_timing() const noexcept { return camera_timing_; }
  // Track constraint links (tracking_links.cpp; spec 4.5, 6.2). Points target `entry` of a Track
  // tag at one track, capturing references and offsets so the owner stays where it is. One undo step.
  ActionResult set_track_target(Uuid tag, Uuid entry, TrackRef track);
  // The listed tracks of `tracker` become the tag's targets: `entry` takes the first, the others
  // follow it as new entries; tracks it already follows are skipped. One undo step.
  ActionResult add_track_targets(Uuid tag, Uuid entry, Uuid tracker, const std::vector<Uuid>& tracks);
  // Create Null: one Null per selected track (locked tracks too: it changes no tracking data),
  // under the tracker, named after the track, on its attach point, with a zero-offset Track tag
  // (Position X/Y). The tracker and its track selection stay selected. One undo step.
  ActionResult create_nulls(Uuid tracker);
  // Stabilize (spec 4.7, 7; tracking_stabilize_commands.cpp): the footage gets a Stabilize tag
  // following the selected tracks (one: Position; two or more: Position, Rotation and Scale), its
  // Reference Frame the source frame shown now; an existing Stabilize tag of this tracker gains
  // the tracks it lacks. The tag is selected. One undo step.
  ActionResult stabilize(Uuid tracker);
  // Set Reference Here: each Stabilize tag's Reference Frame becomes the source frame its footage
  // shows now (an ordinary edit: keys when animated or with Auto Key). One undo step.
  ActionResult set_stabilize_reference(const std::vector<Uuid>& tags);
  // Link to Track (track_link_commands.cpp; spec 4.6, 6.3-6.5): a track link graph tag per target
  // (a Number, a Vec2D component or a whole Vec2D socket) with no track yet, so nothing moves
  // until a marker is picked. `created` receives the new links. One undo step.
  ActionResult link_to_track(const std::vector<AnimationPropertyAddress>& targets, std::vector<NodeGraphRef>* created = nullptr);
  // Rewire track links (one undo step each call). Every driven property keeps its current value:
  // the link's Offset is captured at the playhead (on a lost frame from the nearest tracked one);
  // a keyed Offset is left to its keys. An empty `track` clears the links' track.
  ActionResult set_link_track(const std::vector<NodeGraphRef>& links, TrackRef track);
  ActionResult set_track_link_output(const std::vector<NodeGraphRef>& links, TrackLinkOutput output);
  ActionResult set_track_link_space(const std::vector<NodeGraphRef>& links, TrackSampleSpace space);
  ActionResult set_track_link_mode(const std::vector<NodeGraphRef>& links, PropertyLinkMode mode);
  // Offset back to 0 (an ordinary edit: keys where the Offset is animated or Auto Key is on).
  ActionResult reset_track_link_offsets(const std::vector<NodeGraphRef>& links);
  // Pin to Surface (tracking_pin_surface.cpp, surface_pin.hpp; spec 4.8, 8.1): each artwork's own
  // topmost Corner Pin (else a new one at the end of its stack, Destinations mode resting on its
  // incoming corners) is driven by a Surface Pin graph reading `surface`. The placements are
  // captured at the playhead so nothing moves now; pinning a pinned Corner Pin again replaces its
  // pin. Fails on a frame where the surface has no tracked sample. One undo step.
  ActionResult pin_to_surface(const std::vector<Uuid>& artworks, const TrackRef& surface);
  // Snap to Surface: the artworks' pins take the surface's own corners (placements reset to the
  // unit corners: keys where they are animated or with Auto Key). One undo step.
  ActionResult snap_to_surface(const std::vector<Uuid>& artworks);
  // Whether an object can be pinned (an unlocked object other than a tracker or tracked footage),
  // and whether the document holds any surface track.
  [[nodiscard]] bool pinnable(const Uuid& object) const;
  [[nodiscard]] bool has_surface_tracks() const;
  // Pin to Surface · Envelope (tracking_pin_envelope.cpp; spec 4.8, 8.2): vector artwork (shapes,
  // groups) is wrapped in a new Envelope (the shared Create-as-parent wrap, cage fitted to it) whose
  // corners, in Destinations mode, follow `surface` through an Envelope Surface Pin graph; the inside
  // is a bilinear deformation. Captured so nothing moves now. One undo step with the wrap.
  ActionResult pin_to_surface_envelope(const std::vector<Uuid>& artworks, const TrackRef& surface);
  // Whether every artwork is vector artwork an Envelope pin can wrap.
  [[nodiscard]] bool envelope_pinnable(const std::vector<Uuid>& artworks) const;
  // Follow Surface (tracking_follow_surface.cpp; spec 9): the selected vector shapes are wrapped in
  // a Perspective Envelope whose corners follow `surface` (the Pin to Surface · Envelope route),
  // captured so nothing moves now; the shapes' own animation composes with the surface's motion.
  // Refused for a shape whose Envelope already follows a surface. One undo step.
  ActionResult follow_surface(const std::vector<Uuid>& shapes, const TrackRef& surface);
  // Whether an object is vector artwork Follow Surface can wrap.
  [[nodiscard]] bool followable(const Uuid& object) const;
  // Perspective stabilization (tracking_perspective_commands.cpp, surface_stabilize.hpp; spec 7):
  // the footage gets a Corner Pin (Destinations, resting on the plate) driven by a Perspective
  // Stabilize graph holding `surface` still relative to its Reference Frame (the source frame shown
  // now, snapped to the nearest frame the surface is tracked on). Stabilize with exactly one surface
  // selected runs it. The pin is selected. One undo step.
  ActionResult stabilize_perspective(Uuid tracker, Uuid surface);
  // Set Reference Here for every Perspective Stabilize graph of the footages (an ordinary graph-value
  // edit: keys when animated or with Auto Key), each snapped to its own surface's nearest tracked
  // frame. One undo step.
  ActionResult set_perspective_reference(const std::vector<Uuid>& footages);
  // A typed or reset Reference Frame `number` (a source frame number of `surface`'s footage) snapped
  // to the nearest frame the surface is tracked on, as the 2-D Stabilize does; none without one.
  [[nodiscard]] std::optional<double> perspective_reference_snapped(const TrackRef& surface, double number) const;
  // Surface sampling (Pin to Surface): the sampler shows and picks surface quads only.
  void set_surface_sampling(bool on, Uuid only = {}) noexcept { set_sampling(on, only); surface_sampling_ = on; }
  [[nodiscard]] bool surface_sampling() const noexcept { return sampling_ && surface_sampling_; }
  // Track target sampling (transient, never authored): while a Track target picker is armed the
  // canvas shows and picks the markers of every visible tracker, or only of `only`.
  void set_sampling(bool on, Uuid only = {}) noexcept { sampling_ = on; sampling_tracker_ = on ? only : Uuid{}; surface_sampling_ = false; }
  [[nodiscard]] bool sampling() const noexcept { return sampling_; }
  [[nodiscard]] Uuid sampling_tracker() const noexcept { return sampling_tracker_; }
  [[nodiscard]] const TrackingProgress& progress() const noexcept;
  // Analysis masks and the known lens (spec 9, 11.2; tracking_analysis_commands.cpp): structural
  // analysis inputs of the tracker, one undo step per call, refused while its analysis runs.
  // Accepted results are never re-solved: those analysed under other inputs become older than a
  // mask (lens) edit until Retrack. `analysis_inputs`: the current digests, memoized per document state.
  [[nodiscard]] TrackingAnalysisInputs analysis_inputs(Uuid tracker) const;
  // Appends one entry per shape (an empty list appends one entry without a shape, to be sampled).
  ActionResult add_masks(Uuid tracker, const std::vector<Uuid>& shapes, TrackingMaskMode = TrackingMaskMode::exclude);
  ActionResult set_mask_shape(Uuid tracker, std::size_t index, Uuid shape); // an empty shape clears the entry
  ActionResult set_mask_mode(Uuid tracker, const std::vector<std::size_t>& indices, TrackingMaskMode);
  ActionResult move_mask(Uuid tracker, std::size_t index, int offset);
  ActionResult remove_masks(Uuid tracker, std::vector<std::size_t> indices);
  // A new calibration (validated against the footage). Surface keys keep their corners; their
  // positions (the projective centre under the lens) follow.
  ActionResult set_lens(Uuid tracker, const TrackingLens&, const std::string& label = "Edit Lens Calibration");
  // A lens measured on a `width` x `height` frame (Lens Calibration's Apply, a lens preset; TRACK-004 T4b)
  // as the tracker's Known lens: scaled to the footage when only the size differs (same aspect), refused
  // for another aspect. One undo step; an accepted solve becomes Outdated as with any lens edit.
  ActionResult apply_measured_lens(Uuid tracker, const TrackingLens&, double width, double height, const std::string& label);
  // Occlusion matte on the existing Mask objects (spec 9): every artwork pinned to one of this
  // tracker's surfaces gets an inverted Mask of the analysis mask's shape as its child, so the
  // footage the shape outlines shows over the insert. One undo step; the Masks become the selection.
  [[nodiscard]] std::vector<Uuid> pinned_inserts(Uuid tracker) const;
  ActionResult holdout_from_mask(Uuid tracker, std::size_t index);
  bool follow{true}; // transient
 private:
  struct RunTrack final { Uuid id; std::uint64_t input_revision{}; std::size_t index{}; }; // index: its record
  // Starts a validated job over `request` (its tracks' unique ids in lane order become run_).
  ActionResult launch(Uuid tracker, const ImageIntent&, TrackingJobRequest, std::string message, std::string label);
  // `later`: a source frame no timeline frame shows goes to the next shown one (else the previous).
  ActionResult go_to_source(Uuid tracker, const SourceFrameId&, bool later = true);
  // Edits animated track channels: keys the current frame when the channel's animation track is
  // enabled (Auto Key creates it), else the base value. One undo step, or the open transaction's.
  struct ChannelEdit final { Uuid track; TrackingChannel channel{}; double value{}; };
  ActionResult edit_channels(Uuid tracker, const std::vector<ChannelEdit>&, const std::string& label);
  ActionResult rewire_track_links(const std::vector<NodeGraphRef>&, const std::string& label,
                                  const std::function<bool(const Document&, const Uuid& owner, PropertyLink&)>& edit);
  // Keys on the displayed frame: a point's position, a surface's corners (its position is their centre).
  struct KeyEdit final { Uuid track; Point position; SurfaceQuad corners{}; };
  // `hidden`: surfaces the caller dropped because no corners are shown on this frame (named in the status).
  ActionResult commit_keys(Uuid tracker, const std::vector<KeyEdit>&, const SourcePlate& displayed, std::size_t hidden = 0);
  // A surface's corners shown on `frame`: its key there, else its sample there.
  [[nodiscard]] std::optional<SurfaceQuad> shown_surface(const MotionTrackerIntent&, const PointTrackIntent&, const SourceFrameId&) const;
  ActionResult add_surface(const SurfaceQuad&, const SourcePlate& displayed);
  ScenePick scene_pick_;
  ActionResult apply_scene(Uuid tracker, const CameraSceneAlignment&, std::string_view label);
  const MotionTrackerIntent* scene_tracker_edit(Uuid tracker, std::string& refusal) const;
  bool surface_mode_{};
  std::vector<Point> picks_; // surface corners picked so far (source px), on `picks_frame_`
  SourceFrameId picks_frame_;
  std::string run_label_{"Accept Point Tracking"};
  EditorCore& editor_;
  std::optional<Uuid> armed_;
  Uuid armed_tracker_;
  std::unique_ptr<TrackingJob> job_;
  std::unique_ptr<CameraTrackJob> camera_job_;
  ActionResult start_run(Uuid tracker, int direction, bool single_step, const RunRange* range);
  ActionResult launch_camera(Uuid tracker, bool track, bool refine = false);
  bool poll_camera(bool allow_follow);
  // Dense Point Cloud: the running job, then its written capture until the desktop placed it.
  std::unique_ptr<DenseCloudJob> dense_job_;
  std::shared_ptr<const CameraSolve> dense_solve_;  // the solve snapshot the job reads
  CameraSceneAlignment dense_scene_;                // the alignment its points were written under
  std::filesystem::path dense_file_;                // the written capture (empty: none is waiting)
  std::size_t dense_points_{};
  std::string dense_timing_;                        // the finished job's stage times, for its status
  bool poll_dense();
  void stop_dense();
  void end_dense();
  [[nodiscard]] bool dense_inputs_kept() const;
  // Outdated check per tracker: the inputs digest of one document state (session and restore
  // generations, mutation revision) and the per-track sample digests it reuses.
  struct SolveInputsMemo final {
    std::uint64_t session{}, restore{}, revision{}, digest{};
    CameraSolveSampleMemo samples;
  };
  mutable std::unordered_map<Uuid, SolveInputsMemo> solve_inputs_;
  // The tracker's current inputs digest (camera_solve_inputs_digest), memoized per document state.
  [[nodiscard]] std::uint64_t solve_inputs_digest(Uuid tracker) const;
  std::uint64_t solve_revision_{}; // the session's last accepted solve revision (never repeats, also across undo)
  CameraTiming camera_timing_;
  std::shared_ptr<const ImagePixels> displayed_;
  Uuid document_, tracker_;
  std::vector<RunTrack> run_;
  std::shared_ptr<const TrackingFrameTable> run_frames_; // the tracker's frame table the run extends
  std::unordered_map<Uuid, std::uint64_t> placed_; // fresh placements awaiting their sized first run
  // Drops selected tracks the current document no longer holds (once per document state).
  void prune_selection() const;
  mutable std::unordered_map<Uuid, std::vector<Uuid>> selection_; // tracker -> tracks, sorted by handle
  mutable std::uint64_t selection_revision_{1};
  mutable Uuid pruned_document_;
  bool sampling_{};
  Uuid sampling_tracker_;
  bool surface_sampling_{};
  mutable std::array<std::uint64_t, 3> pruned_state_{}; // session/restore generation, mutation revision
  std::uint64_t session_generation_{}, restore_generation_{};
  std::string source_digest_, source_locator_, source_interpretation_;
  std::shared_ptr<const VideoIntent> source_timing_;
  std::shared_ptr<VideoFrameSource> source_;
  std::unique_ptr<TrackingProgress> progress_;
  std::unique_ptr<TrackingFactsCache> facts_;
  std::shared_ptr<TrackingSurfaceKeys> surface_keys_; // surface key templates shared by this editor's runs (bounded)
  std::chrono::steady_clock::time_point followed_at_{};
};
} // namespace vecto::core
