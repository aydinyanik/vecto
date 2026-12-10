#pragma once

#include "keyframe_marker.hpp"
#include "timeline_key_model.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "timeline_frame_header.hpp"
#include "timeline_range_style.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTableView>
#include <array>
#include <limits>
#include <unordered_map>

namespace vecto::ui::windows {
struct TimelineObjectRow {
  core::Uuid owner;
  std::optional<core::Uuid> track;
  QColor color{};
};

class TimelineVisibilityTable final : public QTableView {
 public:
  TimelineVisibilityTable(core::EditorServices& editor, std::function<void(const core::ActionResult&)> command,
                          QWidget* parent);
  // Dope-sheet key cells. Indexes of empty cells are invalid.
  [[nodiscard]] TimelineKeyModel& keyModel() const;
  [[nodiscard]] const TimelineKeyCell* keyCell(int row, int column) const;
  [[nodiscard]] QModelIndex keyIndex(int row, int column) const;
  [[nodiscard]] QModelIndex keyAt(const QPoint& point) const;
  [[nodiscard]] QModelIndexList selectedKeys() const;
  void selectKey(int row, int column, bool selected = true);
  [[nodiscard]] int rowCount() const;
  [[nodiscard]] int columnCount() const;
  void setRows(std::vector<TimelineObjectRow> rows);
  void refreshObjectColors();
  const std::vector<TimelineObjectRow>& rows() const;
  int trackRow(const core::Uuid& track) const;
  void setRangeTool(bool active);
  bool rangeTool() const;
  bool rangeDragging() const;
  void setLinkKeys(bool enabled);
  bool linkKeys() const;
#include "timeline_key_overlays.inc"
  std::function<void()> viewChanged;
  double frameWidth() const;
  double frameOffset() const;
  double frameAt(double x) const;
  double frameX(double frame) const;
  void setFrameWidth(double width);
  void setVisibleFrames(int start, int end);
  int columnAt(int x) const;
  QModelIndex indexAt(const QPoint& point) const override;
  QRect visualRect(const QModelIndex& index) const override;
  void scrollTo(const QModelIndex& index, ScrollHint hint = EnsureVisible) override;
  void cancelRangeDrag();
  bool visibilityEvent(QObject* watched, QEvent* event, bool space_held);
  void setDrawingLane(class TimelineDrawingLane* lane) { drawing_lane_ = lane; }

 protected:
  void updateGeometries() override;
  void paintEvent(QPaintEvent*) override;

 private:
  TimelineFrameHeader* frame_header() const;
  void sync_frame_geometry(double width, double offset);
  struct ModeSpan {
    double left{}, right{};
    bool inherit{};
  };
  struct Visual {
    std::vector<core::VisibilityRegion> bands;
    std::vector<ModeSpan> modes;
    std::vector<QPair<double,double>> inherited;
    bool editable{};
  };
  struct Gesture {
    core::Uuid owner;
    std::vector<core::Uuid> targets;
    core::VisibilityRegion region;
    double frame{}, last_frame{};
    QPointF press;
    int part{};
    bool cut{}, symmetric{}, started{};
    core::Visibility value{core::Visibility::off};
  };
  Visual& visual(const core::Uuid& owner);
  void paint_bands(QPainter& painter, int row, const TimelineObjectRow& data, int top, int height);
  void paint_keys(QPainter& painter, int row);
  void apply_drag(QPointF point);
  core::EditorServices& editor_;
  std::function<void(const core::ActionResult&)> command_;
  TimelineKeyModel* key_model_{};
  LatestPointerFrameCoalescer pointer_;
  std::vector<TimelineObjectRow> rows_;
  std::unordered_map<std::string,Visual> visuals_;
  std::optional<Gesture> gesture_;
  std::uint64_t cache_revision_{};
  int cache_width_{}, hover_row_{-1}, hover_part_{2};
  double cache_scroll_{-1}, cache_cell_{};
  double hover_frame_{};
  bool range_tool_{}, link_keys_{}, scale_tool_{};
  int scale_anchor_{};
  std::optional<QRectF> marquee_;
  class TimelineDrawingLane* drawing_lane_{};
};
#include "timeline_visibility_gestures.inc"
}  // namespace vecto::ui::windows
