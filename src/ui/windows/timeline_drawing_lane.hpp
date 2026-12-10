#pragma once
#include "drawing_hover_preview.hpp"
#include "drawing_thumbnails.hpp"
#include "timeline_tween_marks.hpp"
#include "timeline_waveform.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <QtCore/QRectF>
#include <functional>
#include <optional>

class QEvent;
class QMenu;
class QPainter;

namespace vecto::ui::windows {
class TimelineVisibilityTable;

// Dope Sheet row-size preference (Small/Medium/Large), shared with the Drawing menu.
int& drawing_row_size();

// Dope Sheet exposure lane of Drawing Layer rows: bars with drawing thumbnails
// and numbers. A click jumps there and selects the exposure (Shift adds, Ctrl
// toggles); selected exposures share the timeline selection with keys, so a drag
// moves both and Alt-drag reuses the drawings. Dragging a right edge changes the
// hold of every selected exposure (rippling later exposures). Touching holds of one
// drawing never merge on their own: hovering their seam shows a join button. Right-click opens
// the Drawing menu and hovering shows a large preview. A tween span shows its eased
// in-between ticks and Ease Out/In handles; clicking an in-between opens the Tween bar
// without selecting. Row size is a workspace preference (Small/Medium/Large), never
// document state.
class TimelineDrawingLane final : public QObject {
 public:
  TimelineDrawingLane(core::EditorServices& editor, TimelineVisibilityTable& table,
                      std::function<void(core::ActionResult)> command, std::function<void()> relayout);
  ~TimelineDrawingLane() override;

  // Row height for an object row; 0 unless `owner` is a Drawing Layer or an
  // audio clip or Sound, whose row shows its waveform.
  [[nodiscard]] int row_height(const core::Uuid& owner) const;
  void set_view(int view) { view_ = view; hide_preview(); }
  [[nodiscard]] int view() const { return view_; }
  void paint(QPainter& painter, const core::Uuid& owner, QRectF row);
  void prune_waveforms();
  // Viewport mouse/keyboard events forwarded by the timeline; true when consumed. Not
  // QObject::event: the lane's own events (timers, deferred deletes) stay with QObject.
  bool viewport_event(QEvent* event);
  // Called only after the timeline distinguishes a click from a marquee drag.
  bool open_gap_tween_bar(QPointF point);
  // Cel, timing, navigation, onion and row-size commands for the selected Drawing Layers.
  void populate_menu(QMenu& menu);
  // Exposure bars whose row and frames meet `rect` (viewport coordinates).
  [[nodiscard]] std::vector<core::DrawingExposureRef> exposures_in(QRectF rect) const;
  // A marquee in progress shows its result instead of the editor's selection.
  void set_marquee_preview(std::optional<std::vector<core::DrawingExposureRef>> preview);
  // Library entries of the Drawing menu (Stage 12c), installed by the application window
  // that hosts the Assets panel: save a layer's drawings (the frames of its selected
  // exposures, or all) and pick drawing assets for the selected layer.
  struct LibraryActions final {
    std::function<void(const core::Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> frames)> save;
    std::function<void()> insert;
  };
  static void set_library_actions(LibraryActions actions);

 private:
  struct Drag {
    core::Uuid layer;
    core::DrawingExposure exposure;
    QPointF press;
    double press_frame{};
    bool edge{}, copy{}, started{};
    Qt::KeyboardModifiers modifiers;
    std::int32_t delta{};
  };
  // The boundary between two touching holds of one drawing, where a join button merges them.
  struct Seam {
    core::Uuid layer;
    std::int32_t frame{};
  };
  struct Hit {
    core::Uuid layer;
    std::optional<core::DrawingExposure> exposure;
    double frame{};
    bool edge{};
  };
  // Dragging a tween span's Ease Out or Ease In handle, inside one transaction.
  struct EaseDrag {
    core::Uuid layer;
    std::int32_t start{};
    bool ease_in{};
  };
  [[nodiscard]] std::optional<Hit> hit(QPointF point) const;
  // The tween span of exposure `index` (to key cel B, across any gap) in viewport space.
  [[nodiscard]] QRectF span_rect(const core::Uuid& layer, std::size_t index) const;
  [[nodiscard]] std::optional<std::size_t> tween_span(const Hit& target) const;
  [[nodiscard]] std::optional<TweenHandle> tween_handle(const Hit& target, QPointF point) const;
  [[nodiscard]] std::optional<Seam> seam_at(QPointF point) const;
  [[nodiscard]] QRectF seam_button(const Seam& seam) const;
  [[nodiscard]] QRectF gap_rect(const core::Uuid& layer, std::size_t index) const;
  [[nodiscard]] std::optional<std::size_t> gap_at(const Hit& target) const;
  [[nodiscard]] QRectF bar_rect(QRectF row) const;
  void populate_tween_menu(QMenu& menu, const core::DrawingExposureRef& clicked);
  void gap_menu(const Hit& target, std::size_t index, QPoint global);
  void jump(double frame);
  void focus_cel(const core::Uuid& layer, const core::Uuid& drawing, double frame);
  void populate_timing_menu(QMenu& timing);
  void populate_role_menu(QMenu& role);
  void populate_onion_menu(QMenu& onion);
  void hover(QPointF point);
  void hide_preview();

  core::EditorServices& editor_;
  TimelineVisibilityTable& table_;
  std::function<void(core::ActionResult)> command_;
  std::function<void()> relayout_;
  DrawingThumbnails thumbnails_;
  DrawingHoverPreview preview_{thumbnails_};
  TimelineWaveform waveform_;
  std::optional<Drag> drag_;
  std::optional<EaseDrag> ease_drag_;
  std::optional<Seam> seam_;
  std::optional<std::vector<core::DrawingExposureRef>> marquee_;
  bool cursor_owned_{};
  int view_{};
  std::vector<core::DrawingExposureRef> link_targets_;
};

}  // namespace vecto::ui::windows
