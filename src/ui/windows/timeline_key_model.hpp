#pragma once

#include "keyframe_marker.hpp"
#include "vecto/core/animation.hpp"

#include <QtCore/QAbstractTableModel>
#include <QtGui/QColor>
#include <cstdint>
#include <vector>

namespace vecto::ui::windows {

// One dope-sheet frame cell: every key of a track whose time falls in that frame.
struct TimelineKeyCell {
  int column{};
  double frame{};  // The first key's exact time places the marker.
  KeyframeMarker marker{};
  core::AnimationInterpolation interpolation{};
  std::vector<core::Uuid> keys;
  std::vector<double> frames;
};

// Dope-sheet cells stored per row and sorted by column. Only key cells exist, so
// rows × frames of empty cells cost nothing to build, resize or clear. data()
// answers the keyframe roles of keyframe_marker.hpp for tooltips, accessibility
// and lookups.
class TimelineKeyModel final : public QAbstractTableModel {
 public:
  using QAbstractTableModel::QAbstractTableModel;

  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
  Qt::ItemFlags flags(const QModelIndex& index) const override;

  void setRowCount(int rows);
  void setColumnCount(int columns);
  // Frame of column 0; the frame header labels every fifth frame.
  void setFirstFrame(std::int32_t frame);
  // Removes every cell, as a model reset.
  void clearContents();
  // Replaces a row's cells; `cells` must be sorted by column.
  void setRowKeys(int row, const core::Uuid& track, QColor color, std::vector<TimelineKeyCell> cells);

  [[nodiscard]] const TimelineKeyCell* cell(int row, int column) const;
  [[nodiscard]] const std::vector<TimelineKeyCell>& cells(int row) const;
  [[nodiscard]] QColor color(int row) const;
  [[nodiscard]] const core::Uuid& track(int row) const;

 private:
  struct Row {
    core::Uuid track;
    QColor color;
    std::vector<TimelineKeyCell> cells;
  };
  const Row& row_at(int row) const;
  std::vector<Row> rows_;
  int columns_{};
  std::int32_t first_frame_{};
};

}  // namespace vecto::ui::windows
