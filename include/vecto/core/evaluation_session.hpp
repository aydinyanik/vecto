#pragma once
// Evaluation state owned by the Editor (architecture plan step 31): the evaluator and its caches,
// the thread it evaluates on, the frame the UI reads, the latest evaluation warning and the node
// graph viewport preview.
//
// Threads. Evaluation jobs run on the evaluation thread. Each publishes an immutable snapshot of
// what the UI reads; the UI thread adopts the latest one into a frame of stable objects (references
// to them stay valid across evaluations, as references into the evaluator did). UI-thread code
// reaches the evaluator itself only through evaluator(), which first waits until the evaluation
// thread is idle; during continuous input such a wait is counted, because there it should not occur.
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/evaluation_worker.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/image_defects.hpp"
#include "vecto/core/node_graph.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::core {

// Everything one evaluation publishes for the UI.
struct FrameSnapshot final {
  std::uint64_t generation{};
  EvaluatedScene scene;
  SceneCornerPins corner_pins;  // the scene's FX-group Corner Pins, for canvas picks (built off the UI thread)
  std::optional<Document> sampled;
  // Artboards whose animation `sampled` holds (artboard_scope_includes); nullopt: every owner.
  std::optional<std::unordered_set<Uuid>> scope;
  EvaluationMetrics totals;
  EvaluationQuality quality{EvaluationQuality::preview};
  std::shared_ptr<const EditorCameraView> camera;
  std::vector<RigChainResult> rig_chains;
  std::vector<ConstraintTagState> constraint_tags;
  bool physics_pending{};
  bool optical_flow_pending{};
  // What the frame renders, apart from the view it was evaluated for and its quality: the
  // playback cache's identity of the document's rendered state at the frame's time. A new
  // frame with the same value shows the same content (a zoom, a pan, a refinement, a frame
  // the cache filled). Empty when unknown (no playback cache, an uncommitted preview).
  std::string rendered_state;
  std::shared_ptr<const std::vector<PhysicsDefinition>> physics_definitions;  // null: no simulation
  std::vector<PhysicsMeshPreview> physics_meshes;
  std::vector<PhysicsMotorState> physics_motors;
  std::vector<PhysicsConstraintState> physics_constraints;
  std::unordered_map<std::string, AffineTransform> physics_clone_poses;
  std::unordered_map<Uuid, double> physics_masses;
  GraphEvaluation graph_evaluation;
  std::optional<EvaluationWarning> warning;
  // The editor's own evaluation (not, say, a Final export): its warning becomes evaluation_warning.
  bool editor_warning{true};
  // A later snapshot replaced an unadopted one: its damage covers only its own evaluation.
  bool skipped{};
};

// Evaluator settings the UI changes during continuous input. They apply to the evaluator when it is
// idle and at the start of every job.
struct EvaluationSettings final {
  EvaluationQuality quality{EvaluationQuality::preview};
  double view_scale{1.0};
  std::string playback_view;  // the canvas signature playback images are cached for
  CanvasIsolation canvas_isolation;
  std::vector<FxStagePreviewSource> fx_stage_preview;
  std::vector<MaterialChannelRequest> material_channel_preview;
  GraphChannelViews graph_channel_views;
};

class EvaluationSession final {
 public:
  EvaluationSession();
  ~EvaluationSession();
  EvaluationSession(const EvaluationSession&) = delete;
  EvaluationSession& operator=(const EvaluationSession&) = delete;

  // UI thread: the evaluator once the evaluation thread is idle, after adopting its last frame.
  [[nodiscard]] RectangleEvaluator& evaluator();
  // Jobs on the evaluation thread only.
  [[nodiscard]] RectangleEvaluator& worker_evaluator() noexcept { return evaluator_; }

  // Runs one evaluation job on the evaluation thread, after applying the settings below. `job`
  // evaluates and returns the warning to publish. run() waits and adopts; post() returns at once.
  // `editor_warning` false keeps evaluation_warning (an export's warning goes to its caller).
  using Job = std::function<std::optional<EvaluationWarning>(RectangleEvaluator&)>;
  void run(const Job& job, bool editor_warning = true);
  // Strict candidate evaluation: warnings/exceptions restore the evaluator without publishing
  // a candidate frame. The caller commits its prepared intent/history on success, on the UI
  // thread without event-loop reentry. Both jobs borrow inputs until this synchronous call returns.
  [[nodiscard]] std::optional<EvaluationWarning> run_candidate(const Job& job, const Job& restore);
  void post(Job job);
  // UI thread: evaluator settings, applied at once when the evaluation thread is idle and by every
  // later job. Return whether the setting changed.
  bool set_quality(EvaluationQuality quality);
  bool set_canvas_isolation(CanvasIsolation isolation);
  bool set_fx_stage_preview(std::vector<FxStagePreviewSource> sources);
  bool set_material_channel_preview(std::vector<MaterialChannelRequest> requests);
  // The canvas's channel view of `object`; the Main view clears it.
  bool set_graph_channel_view(const Uuid& object, GraphChannelView view);
  // Keep the captured scope and admit newly duplicated/instanced roots when active.
  bool include_canvas_isolation_roots(const std::vector<Uuid>& roots);
  bool set_view_scale(double scale);
  // Returns whether the shown frame may need evaluating again for this view.
  bool set_playback_view(std::string view);
  [[nodiscard]] const EvaluationSettings& settings() const noexcept { return settings_; }
  // UI thread: the next evaluation does not retain its scene in the playback cache (set on the
  // evaluator when the evaluation thread is idle, otherwise taken by the next job that starts).
  void defer_playback_retention();
  // UI thread, without waiting: the evaluator's decoded images and audio. Only the UI thread
  // changes them (through evaluator(), which waits), so reading them while a job runs is safe.
  [[nodiscard]] std::shared_ptr<const ImagePixels> image_pixels(const ImageIntent& image) const {
    return evaluator_.image_pixels(image);
  }
  [[nodiscard]] ImagePixelResolver image_resolver() const { return evaluator_.image_resolver(); }
  [[nodiscard]] std::shared_ptr<const SoundAudioData> sound_audio(const SoundAudioSource& source) const {
    return evaluator_.sound_audio(source);
  }
  [[nodiscard]] SoundAudioResolver sound_audio_resolver() const { return evaluator_.sound_audio_resolver(); }
  // UI thread: takes the latest publication into frame(). Returns whether there was a newer one.
  bool adopt();
  // Called on the evaluation thread after each posted job publishes (the UI then adopts on its thread).
  void set_published_callback(std::function<void()> callback);

  // UI thread: the adopted frame.
  [[nodiscard]] const FrameSnapshot& frame() const noexcept { return frame_; }

  // Continuous input (scrubbing, playback): evaluations post without waiting when asynchronous
  // evaluation is enabled, and waits for the evaluation thread are counted. Edits, drags and
  // creation evaluate synchronously, so each frame shows the input that caused it (user decision).
  void set_asynchronous(bool enabled) noexcept { asynchronous_ = enabled; }
  [[nodiscard]] bool asynchronous() const noexcept { return asynchronous_; }
  // Whether a job is running or posted on the evaluation thread.
  [[nodiscard]] bool busy() { return !worker_.idle(); }
  // Whether a frame is still being evaluated or waits to be; a finished frame's after_job
  // work (cache retention) does not count.
  [[nodiscard]] bool producing() { return worker_.producing(); }
  class ContinuousInput;
  [[nodiscard]] bool continuous() const { return continuous_ > 0; }
  // Waits on a busy evaluation thread that happened during continuous input.
  [[nodiscard]] std::uint64_t continuous_waits() const noexcept { return continuous_waits_; }

  std::optional<EvaluationWarning> evaluation_warning;
  // UI thread: NaN/Inf pixels of the images adopted frames showed (NaN Cleanup warnings).
  ImageDefectLog image_defects;
  std::optional<GraphViewportPreview> graph_viewport_preview;
  std::uint64_t graph_viewport_generation{};

 private:
  void apply(const EvaluationSettings& settings);
  [[nodiscard]] FrameSnapshot snapshot(std::optional<EvaluationWarning> warning, bool editor_warning);
  void publish(FrameSnapshot snapshot);

  RectangleEvaluator evaluator_;
  EvaluationSettings settings_;  // UI thread
  std::mutex published_mutex_;
  std::unique_ptr<FrameSnapshot> published_;  // newest unadopted publication
  std::function<void()> on_published_;
  std::uint64_t generation_{};  // evaluation thread
  std::string applied_playback_view_;  // evaluation thread: the view jobs last gave the evaluator
  std::atomic<bool> defer_retention_{};  // set on the UI thread, taken by the next job
  FrameSnapshot frame_;         // UI thread
  bool asynchronous_{};
  int continuous_{};
  std::uint64_t continuous_waits_{};
  // Declared last: the thread stops before the state its jobs use ends.
  EvaluationWorker worker_;
};

// Marks continuous input on the UI thread for its lifetime.
class EvaluationSession::ContinuousInput final {
 public:
  explicit ContinuousInput(EvaluationSession& session) noexcept : session_(&session) { ++session_->continuous_; }
  ContinuousInput(ContinuousInput&& other) noexcept : session_(std::exchange(other.session_, nullptr)) {}
  ~ContinuousInput() {
    if (session_) --session_->continuous_;
  }
  ContinuousInput(const ContinuousInput&) = delete;
  ContinuousInput& operator=(const ContinuousInput&) = delete;
  ContinuousInput& operator=(ContinuousInput&&) = delete;

 private:
  EvaluationSession* session_;
};

}  // namespace vecto::core
