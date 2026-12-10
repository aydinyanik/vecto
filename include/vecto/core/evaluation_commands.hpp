#pragma once
// Evaluation commands: the evaluator and its warnings, evaluation quality and final export evaluation,
// the editor camera, view scale and playback view, and canvas selection owners.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluation_session.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `evaluation`; borrows the owning Editor, which outlives it.
class EvaluationCommands final {
 public:
  explicit EvaluationCommands(EditorCore& editor) noexcept : editor_(editor) {}
  EvaluationCommands(const EvaluationCommands&) = delete;
  EvaluationCommands& operator=(const EvaluationCommands&) = delete;
  void inject_evaluation_failure(std::string reason);
  [[nodiscard]] EvaluationResult evaluate_final_for_export(
      std::uint64_t exact_document_generation);
  ActionResult request_evaluation_quality(
      EvaluationQuality quality,
      std::optional<std::uint64_t> expected_generation = std::nullopt);
  [[nodiscard]] const std::optional<EvaluationWarning>& evaluation_warning() const noexcept;
  // Image objects whose decoded frames hold NaN/Inf pixels (render-engine defects).
  [[nodiscard]] std::vector<ImageDefects> image_defects() const;
  [[nodiscard]] std::optional<ImageDefects> image_defects(const Uuid& owner) const;
  // Advances whenever the defects a warning shows change.
  [[nodiscard]] std::uint64_t image_defects_revision() const noexcept;
  void set_playback_view(std::string signature);
  void set_evaluation_view_scale(double device_pixels_per_document_unit);
  [[nodiscard]] Uuid canvas_selection_owner(const DrawItem& item) const noexcept;
  ActionResult toggle_canvas_isolation(CanvasIsolationMode mode);
  ActionResult set_fx_stage_preview(std::vector<FxStagePreviewSource> sources);
  // View state (procedural-materials.md 10): the Material channel captures the 3D Preview
  // panel shows, published in EvaluatedScene::material_channels. Never authored or rendered.
  ActionResult set_material_channel_preview(std::vector<MaterialChannelRequest> requests);
  // View state (procedural-materials.md 6.1): the output or Viewer the canvas draws in
  // object `object`'s place, remembered for the session. Never authored or rendered.
  ActionResult set_graph_channel(const Uuid& object, GraphChannelView view);
  [[nodiscard]] GraphChannelView graph_channel(const Uuid& object) const;
  [[nodiscard]] const CanvasIsolation& canvas_isolation() const noexcept;
  void set_editor_camera(std::shared_ptr<const EditorCameraView> camera);
  // Shows these Rig Bindings at rest (a bound cel being painted) and re-evaluates
  // when the set changes. View-only; never recorded in history.
  void set_rest_bindings(std::vector<Uuid> bindings);
  // Re-evaluates `owners` on the next frame although the document did not change: derived
  // data they read (a new 3D particle disk cache) changed outside it.
  void reevaluate_owners(const std::vector<Uuid>& owners);
  // Waits until the evaluation thread is idle (tests, benchmarks and the application layer).
  [[nodiscard]] const RectangleEvaluator& evaluator() const;
  // Asynchronous evaluation (step 31): continuous input posts evaluations instead of waiting, and
  // the UI adopts each published frame on its thread. `callback` runs on the evaluation thread
  // after a frame is published; it must only schedule adopt_published_frame() on the UI thread.
  void set_asynchronous_evaluation(bool enabled, std::function<void()> published = {});
  // UI thread: takes the newest published frame. Returns whether there was one.
  bool adopt_published_frame();
  // The adopted frame's generation. Any UI read that waits for the evaluator also adopts, so a
  // display compares this with the generation it last showed rather than trusting adoption alone.
  [[nodiscard]] std::uint64_t frame_generation() const noexcept;
  // Marks continuous input (scrubbing, playback) for its lifetime.
  [[nodiscard]] EvaluationSession::ContinuousInput continuous_input();
  // Waits on a busy evaluation thread during continuous input (expected to stay zero).
  [[nodiscard]] std::uint64_t continuous_input_waits() const noexcept;
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
