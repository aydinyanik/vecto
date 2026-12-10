#pragma once
#include "clips_panel.hpp"
#include "dope_sheet_presentation.hpp"
#include "editorial_timeline_preview.hpp"
#include "animation_track_labels.hpp"
#include "fps_presets.hpp"
#include "segmented_checkbox.hpp"
#include "latest_pointer_frame_coalescer.hpp"

#include "../numeric_field.hpp"
#include "timeline_playhead_widgets.hpp"
#include "timeline_overview.hpp"
#include "timeline_playback_cache.hpp"
#include "timeline_power_slider.hpp"
#include "timeline_track_delegate.hpp"
#include "drawing_flip.hpp"
#include "timeline_visibility_table.hpp"
#include "fcurve_editor.hpp"
#include "timeline_reveal_event.hpp"
#include "node_graph_panel.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonObject>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QAction>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <memory>
#include <utility>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QTreeWidgetItemIterator>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include <unordered_set>
#include <cmath>
#include <functional>
#include <limits>
#include <unordered_map>

namespace vecto::ui::windows {

class TimelineEditorDocks;

class TimelinePanel final : public QWidget {
 public:
  // The host refreshes sampled inspector feedback and this panel, retaining its shell.
  std::function<void()> frameScrubbed;
  // Frames an artboard on the canvas (a Storyboard shot that was opened).
  std::function<void(const core::Uuid&)> frameArtboard;
  // Selects an artboard in the Object Manager, opens and frames it (a Storyboard picture click).
  std::function<void(const core::Uuid&)> revealArtboard;
  std::function<std::pair<std::uint64_t,std::uint64_t>()> particleReplay;
  std::function<void()> valuePreviewed;
  std::function<void()> expandRequested;
  std::function<core::ActionResult(const std::vector<std::string>&)> setKeysRequested;
  TimelinePanel(core::EditorServices& editor, std::function<void()> changed,
                std::function<void()> playback_frame_changed,
                std::function<void(QString)> error, QWidget* parent = nullptr);

  void setTweenBar(QWidget* bar) { bar->setParent(tween_footer_); tween_footer_->layout()->addWidget(bar); }
  bool ownsEditorWidget(const QWidget* widget) const;
  // Play / Pause and its held variants (window-wide): holding the key past a short
  // tap previews and returns to the start frame on release; Shift reverses; Ctrl
  // plays to the next (Shift: previous) visible key. Returns whether it was used.
  bool playbackKey(QKeyEvent* event);
  bool dopeSheetActive() const;
  FCurveEditor* curveEditor() const;
  // Built when Node Graph mode first opens (or in idle time).
  NodeGraphPanel* graphEditor();
  std::function<void(NodeGraphPanel&)> graphEditorCreated;
  void setNodeGraph(core::NodeGraphRef ref, bool open = true);
  void setExpanded(bool expanded);
  // Outside Animation Mode: only the Node Graph editor, without the ruler,
  // transport or editor rail.
  void setNodeGraphOnly(bool only);
  [[nodiscard]] bool nodeGraphActive() const;

  // The desktop supplies its existing dock gutter; standalone panels retain
  // the inline rail. Reparenting removes the rail from the editor's layout.
  void dockModeRail(QWidget* dock, int x, int top);

  [[nodiscard]] std::uint64_t structural_rebuild_count() const noexcept;
  [[nodiscard]] std::uint64_t timer_wakeup_count() const noexcept;

  void refresh(QJsonObject* section_timings = nullptr, bool position_tangent_preview = false);

 protected:
#include "timeline_panel_events.inc"

  void keyPressEvent(QKeyEvent* event) override;
  bool drawing_flip_event(QObject* watched, QEvent* event);
  bool marker_key(const QKeyEvent& event);

 private:
  friend class TimelineHotkeys;
  friend class TimelineEditorDocks;
  TimelineEditorDocks* editor_docks_{};
#include "timeline_panel_reveal.inc"
#include "timeline_key_gestures.inc"
  bool key_area_navigation_event(QObject* watched, QEvent* event);
#include "timeline_key_marquee.inc"

  static QPushButton* button(QString text, QString accessible, QWidget* parent);

  static QPushButton* icon_button(QStringView icon, QString accessible,
                                  QWidget* parent);

  static QCheckBox* group_checkbox(QString text, QString group,
                                    SegmentedCheckBox::Edge edge, QWidget* parent);

  void command(const core::ActionResult& result);

  void playback_command(const core::ActionResult& result);

  bool interactive_scrub_{};
  void finish_scrub();
  void scrub_to_frame(std::int32_t frame, bool interactive = false);

  void frame_command(const core::ActionResult& result);

  void update_timer();
  void refresh_playback_frame();

  #include "timeline_panel_model_state.inc"

  void refresh_playhead(const core::TimelineIntent& timeline);

#include "timeline_panel_model.inc"
#include "timeline_track_selection.inc"
#include "timeline_clipboard.inc"
#include "timeline_color_palette.inc"
#include "timeline_visibility_setup.inc"
#include "timeline_view_range.inc"

  void position_playhead();

  void scrub_at(QObject* surface, QPoint position);

  std::vector<core::TrackKeyRef> cell_keys(const QModelIndex& cell) const;
  void select_cell(int row, int column, Qt::KeyboardModifiers modifiers);

  void move_keys(std::int32_t delta, bool duplicate);
  void delete_keys();

  DopeSheetPresentation* drawing_views_{};
  QWidget* tween_footer_{};
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> playback_frame_changed_;
  std::function<void(QString)> error_;
  QPushButton *rewind_{}, *previous_key_{}, *previous_{}, *play_{}, *next_{},
      *next_key_{}, *fast_forward_{}, *loop_{}, *auto_key_{};
  QCheckBox *position_{}, *rotation_{}, *scale_{};
  ui::ScrubbableDoubleSpinBox* fps_{};
  QComboBox* fps_preset_{};
  core::Uuid fps_board_;
  double displayed_fps_{};
  bool custom_fps_{};
  TimelineOverview* overview_{};
  QAction* mirror_keys_action_{};
  TimelinePowerSlider* range_{};
  TimelinePowerSlider* view_range_{};
  QComboBox *interpolation_{}, *mode_{};
  QComboBox *filter_{}, *content_filter_{};
  QPushButton* cut_tool_{};
  bool animated_only_{};
  QWidget* editor_body_{};
  QWidget* mode_rail_{};
  QWidget* transport_bar_{};
  bool node_graph_only_{};
  QStackedWidget* key_stack_{};
  FCurveEditor* curves_{};
  NodeGraphPanel* node_graph_{};
  ClipsPanel* clips_{};
  QHBoxLayout* body_row_{};
  void ensure_node_graph();
  void ensure_clips();
  void ensure_xsheet();
  void ensure_storyboard();
  class StoryboardView* storyboard_{};
  class XsheetView* xsheet_{};
  QSplitter* splitter_{};
  QTreeWidget* tracks_{};
  // Mute and Solo on one animation layer row.
  struct LayerRow final {
    core::Uuid layer;
    QToolButton* mute{};
    QToolButton* solo{};
    QTreeWidgetItem* item{};
  };
  std::vector<LayerRow> layer_rows_;
  QPushButton* add_layer_{};
  QPushButton* record_target_{};
  QPushButton* source_back_{};
  void rebuild_layer_rows();
  void refresh_layer_controls();
  TimelineVisibilityTable* keys_{};
  class TimelineDrawingLane* drawing_lane_{};
  class MouthChartBar* mouth_bar_{};
  class TimelineMarkerStrip* marker_strip_{};
  // Shows a label color picked for `targets` in the track list and key area.
  void apply_label_color(const std::vector<core::Uuid>& targets, QColor color);
  DrawingFlip drawing_flip_;
  TimelinePlayheadOverlay* playhead_{};
  TimelinePlayheadHandle* playhead_handle_{};
  QTimer timer_;
  QElapsedTimer playback_clock_;
  // Document revision and editor mode of the last full refresh; a played frame changes neither.
  std::optional<std::uint64_t> playback_refresh_revision_;
  int playback_refresh_mode_{-1};
  std::uint64_t playback_frames_{};
  double playback_fps_{};
  QPoint pan_origin_{};
  int pan_horizontal_{};
  int pan_vertical_{};
  int playhead_column_{-1};
  std::uint64_t structural_rebuild_count_{};
  std::uint64_t timer_wakeup_count_{};
  std::uint64_t track_model_document_revision_{};
  std::uint64_t track_model_session_{};
  TrackModelContent track_model_content_;
  core::Uuid track_model_artboard_;
  core::TimelineFilter track_model_filter_{core::TimelineFilter::selection};
  std::vector<core::Uuid> track_model_object_selection_;
  core::TimelineSelection track_model_timeline_selection_;
  std::int32_t track_model_start_{};
  std::int32_t track_model_end_{};
  bool track_model_valid_{};
  bool refreshing_{};
  bool track_selection_mouse_down_{}, track_selection_pending_{}, track_selection_queued_{};
  // The held NavigateKeyPan / NavigateKeyDolly key over the key area (0 when none).
  int navigation_key_{};
  bool panning_{};
  bool zooming_{};
  Qt::MouseButton navigation_button_{Qt::NoButton};
  double zoom_frame_width_{}, zoom_anchor_frame_{}, zoom_anchor_x_{};
  // The playback key whose hold may return to playback_hold_start_frame_.
  int playback_hold_key_{};
  std::int32_t playback_hold_start_frame_{};
  QElapsedTimer playback_hold_clock_;
  bool scrubbing_{};
  std::int32_t scrub_start_frame_{};
  LatestPointerFrameCoalescer scrub_updates_;
  QPointF key_drag_origin_;
  bool key_drag_pending_{}, key_drag_active_{}, key_drag_duplicate_{}, key_toggle_click_{};
  std::vector<core::TrackKeyRef> key_toggle_refs_;
  QPushButton *select_tool_{}, *scale_tool_{};
  bool key_marquee_pending_{}, key_marquee_active_{}, key_scale_drag_{};
  QPointF key_marquee_origin_;
  std::vector<core::TrackKeyRef> key_marquee_before_, key_marquee_preview_;
  std::vector<core::DrawingExposureRef> key_marquee_exposures_before_, key_marquee_exposures_preview_;
  Qt::KeyboardModifiers key_marquee_modifiers_{};
  double key_scale_pivot_{}, key_scale_span_{};
  std::optional<TimelineVisibilityTable::ScaleSelection> key_scale_selection_;
  int key_envelope_handle_{-1};
};

}  // namespace vecto::ui::windows
