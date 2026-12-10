#pragma once
// Pencil commands: the Pencil tool and its strokes (sculpt, knife and Blob Brush strokes, Twirl, cleanup, primitive
// recognition, pressure profiles) and the drawing brush applied to strokes.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {

struct BlobSmoothState;
struct TwirlState;

// Owned by Editor as `pencil`; borrows the owning Editor, which outlives it.
class PencilCommands final {
 public:
  explicit PencilCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PencilCommands(const PencilCommands&) = delete;
  PencilCommands& operator=(const PencilCommands&) = delete;
  ActionResult activate_pencil();
  ActionResult set_drawing_brush(std::optional<AppearanceEntry> brush);
  [[nodiscard]] const std::optional<AppearanceEntry>& drawing_brush() const noexcept;
  // Unsaved brush settings kept for drawing or on strokes ("Keep") this session,
  // newest first; equal settings are kept once. Saving one to the library removes it.
  void keep_temporary_brush(AppearanceEntry brush);
  bool remove_temporary_brush(const AppearanceEntry& brush);
  [[nodiscard]] const std::vector<AppearanceEntry>& temporary_brushes() const noexcept;
  [[nodiscard]] std::shared_ptr<const DrawItem> drawing_brush_preview() const;
  // Live Blob Brush preview: the brush area the stroke will commit, built per sample.
  [[nodiscard]] std::shared_ptr<const DrawItem> blob_brush_preview() const;
  // Blob Brush smoothing (Shift-drag): each step relaxes the outlines of filled
  // paths under the brush; the gesture commits as one undo step.
  ActionResult begin_blob_smooth(const BlobBrushSettings& settings);
  ActionResult smooth_blob_at(Point world_center);
  ActionResult commit_blob_smooth();
  ActionResult cancel_blob_smooth();
  [[nodiscard]] bool blob_smoothing() const noexcept;
  // Twirl brush: while held, points of editable paths under the brush rotate around
  // its center (faster toward the center); reverse turns the other way. Only the
  // touched runs are refit on release, and the gesture commits as one undo step.
  ActionResult begin_twirl(const TwirlSettings& settings);
  ActionResult twirl_at(Point world_center, double seconds, bool reverse = false);
  ActionResult commit_twirl();
  ActionResult cancel_twirl();
  [[nodiscard]] bool twirling() const noexcept;
  // The Fill color of a path the Blob Brush merges into (one solid Fill, nothing else).
  [[nodiscard]] std::optional<Color> blob_fill_color(const Uuid& path) const;
  [[nodiscard]] std::vector<AppearanceEntrySelection> brush_targets() const;
  ActionResult apply_brush(const AppearanceEntry& brush,
      const std::vector<AppearanceEntrySelection>& targets = {}, bool keep_width = false);
  ActionResult restore_brush_settings(const Document& source, const Document& preview,
      const AppearanceEntrySelection& target);
  ActionResult deactivate_pencil();
  ActionResult begin_pencil_stroke(
      geometry::PencilSample first_sample,
      AffineTransform screen_to_world, double smoothing, bool close_path,
      std::optional<PencilSculptTarget> sculpt_target = std::nullopt,
      std::optional<double> knife_width = std::nullopt,
      std::optional<BlobBrushSettings> blob = std::nullopt);
  ActionResult append_pencil_samples(
      const std::vector<geometry::PencilSample>& samples);
  ActionResult commit_pencil_stroke();
  ActionResult cancel_pencil_stroke();
  // With a corner angle, bends turning at least that many degrees stay sharp corners.
  [[nodiscard]] std::optional<PathIntent> preview_pencil_cleanup(const Uuid& path, double cleanup,
      AffineTransform local_to_screen, std::optional<double> corner_angle = std::nullopt) const;
  ActionResult cleanup_pencil_path(const Uuid& path, double cleanup,
      AffineTransform local_to_screen, std::optional<double> corner_angle = std::nullopt);
  [[nodiscard]] std::vector<PrimitiveIntent> preview_pencil_primitives() const;
  ActionResult recognize_pencil_primitives();
  ActionResult set_path_pressure_profile(
      const Uuid& path, std::vector<PathPressureKnot> pressure_profile);
  [[nodiscard]] std::optional<PencilStrokeStatus>
  pencil_stroke_status() const noexcept;
  [[nodiscard]] bool pencil_active() const noexcept;
  [[nodiscard]] std::shared_ptr<const CanonicalPath> pencil_projected_preview() const;
 private:
  friend class Editor;
  friend class EditorCore;
  std::shared_ptr<const CanonicalPath> pencil_source_preview() const;
  const geometry::PencilFitResult& pencil_source_fit(const PencilStrokeState&) const;
  ActionResult commit_knife_contour(PathContourIntent contour,
      std::vector<PathPressureKnot> pressure, const PencilStrokeState& stroke);
  ActionResult commit_blob_area(const PencilStrokeState& stroke);
  // Grows the stroke's live Blob Brush area by one sample.
  static void add_blob_sample(PencilStrokeState& stroke, const geometry::PencilSample& sample);
  EditorCore& editor_;
  std::shared_ptr<BlobSmoothState> blob_smooth_;
  std::shared_ptr<TwirlState> twirl_;
};

}  // namespace vecto::core
