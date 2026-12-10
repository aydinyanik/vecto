#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/tracking_masks.hpp"
#include <QtCore/QAbstractTableModel>
#include <QtGui/QIcon>
#include <array>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>
class QWidget;
namespace vecto::core { struct EditorServices; struct MotionTrackerIntent; struct TrackingExclusion; }
namespace vecto::ui::windows {
// The Tracks list of a Motion Tracker: one virtual row per track from compact cached
// summaries (never per-frame data), a filtered/sorted permutation and stable IDs.
class TrackingListModel final : public QAbstractTableModel {
 public:
  // type: a manual point, an automatic (Camera Track) point or a surface track (icon; sorts in that
  // order). error: the tracker's own match error (mean px); solve_error: the camera solve's
  // reprojection RMS of the track (px, from the accepted snapshot); landmark: its part in the solve.
  enum Column { enabled_column, lock_column, type_column, name_column, status_column, frames_column, error_column, solve_error_column,
                landmark_column, column_count };
  // high_error: a high match error; corrected: tracks with corrections (keys beyond their placement);
  // erratic: tracks the solve's consensus check excluded; high_solve_error: above twice the solve's RMS (at least 1 px).
  enum class Filter { all, lost, high_error, manual, selected, points, surfaces, erratic, high_solve_error };
  // older: tracked, some samples were tracked before a later key (still valid); excluded: the
  // track's Enabled is off at the playhead; changed: the footage changed since it was tracked.
  // Counts follow the consumers' Enabled rule (frames where Enabled is off are never lost or older).
  enum class Status : std::uint8_t { not_tracked, tracked, older, lost, excluded, pending, changed };
  // The Enabled cell's animation feedback (the shared field states).
  enum class KeyState : std::uint8_t { none, between, current, disabled };
  static constexpr int kKeyStateRole = Qt::UserRole + 1;
  struct Row final {
    core::Uuid id;
    QString name;
    bool enabled{true}; // at the playhead (sampled when animated)
    bool locked{};
    KeyState key{KeyState::none};
    Status status{Status::not_tracked};
    int first{-1}, last{-1}; // first/last valid source frame number
    float error{}; // mean px
    bool manual{}; // corrected (manual anchors beyond its placement)
    bool surface{}; // a surface (planar) track
    bool automatic{}; // created by Camera Track (else manual)
    float solve_error{-1}; // the accepted solve's RMS of this track (px; -1: no landmark)
    std::int8_t landmark{-1}; // core::SolvedTrackState in the accepted solve (-1: not part of it)
    std::uint8_t older{}; // why older: 0 a later key, 1 a mask edit, 2 a lens edit
  };
  explicit TrackingListModel(core::EditorServices&, QObject* parent = nullptr);
  // Rebuilds rows of changed record pages only, then reapplies filter and sort.
  void refresh(core::Uuid tracker);
  void set_filter(Filter);
  [[nodiscard]] Filter filter() const noexcept { return filter_; }
  [[nodiscard]] core::Uuid tracker() const noexcept { return tracker_; }
  // The widget whose (themed) palette the status tints must read against.
  void set_palette_source(const QWidget* widget) noexcept { palette_source_ = widget; }
  [[nodiscard]] core::Uuid id_at(int row) const;
  [[nodiscard]] Status status_at(int row) const; // as shown (pending while a run analyses it)
  [[nodiscard]] std::optional<int> row_of(core::Uuid) const; // constant time
  // Selected tracks with a visible row, in row order: what list actions apply to.
  [[nodiscard]] std::vector<core::Uuid> visible_selection() const;
  [[nodiscard]] std::size_t total() const noexcept { return rows_.size(); }
  // Last sort/filter durations, for budgets and diagnostics.
  [[nodiscard]] double last_sort_ms() const noexcept { return sort_ms_; }
  [[nodiscard]] double last_filter_ms() const noexcept { return filter_ms_; }
  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex&, int role) const override;
  bool setData(const QModelIndex&, const QVariant&, int role) override;
  Qt::ItemFlags flags(const QModelIndex&) const override;
  // A row drags as its track (an Object Manager tag drag of kind "track"): dropped on a node graph
  // it adds a Track Sample, dropped on a track picker it picks that track.
  QStringList mimeTypes() const override;
  QMimeData* mimeData(const QModelIndexList&) const override;
  QVariant headerData(int section, Qt::Orientation, int role) const override;
  void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;
  std::function<void(QString)> failed;
  std::function<void()> edited; // a successful inline edit changed the document
 private:
  void rebuild_view();
  // Sampled Enabled and its key state for tracks with Enabled animation; true when any changed.
  bool refresh_animated(core::Uuid tracker);
  [[nodiscard]] Status effective_status(const Row&) const;
  core::EditorServices& editor_;
  const QWidget* palette_source_{};
  core::Uuid tracker_;
  std::vector<Row> rows_; // document order
  std::vector<const void*> pages_; // record pages the rows were built from
  std::vector<std::size_t> page_rows_;
  const void* frames_{}; double fps_{};
  const void* solve_{}; double solve_high_{}; // the accepted solve the rows read (its high solve error, px)
  std::shared_ptr<const core::TrackingExclusion> exclusion_; // the Enabled rule the rows were counted under
  core::TrackingAnalysisInputs inputs_; // the analysis inputs the rows were counted against (older than mask/lens edit)
  int validity_{-1};
  std::vector<int> view_; // filtered + sorted row permutation
  std::vector<int> view_row_; // rows_ index -> view row, -1 when filtered out
  std::unordered_map<core::Uuid, int> record_of_; // track -> rows_ index
  std::vector<int> animated_; // rows_ indices whose Enabled is animated (sampled per refresh)
  Filter filter_{Filter::all};
  int sort_column_{-1}; Qt::SortOrder sort_order_{Qt::AscendingOrder};
  double sort_ms_{}, filter_ms_{};
};
} // namespace vecto::ui::windows
