#include "vecto/platform/environment.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "motion_tracker_controls.hpp"
#include "attribute_tooltips.hpp"
#include "product_dialog.hpp"
#include "tracking_attach_row.hpp"
#include "tracking_track_row.hpp"
#include "tracking_surface_row.hpp"
#include "tracking_analysis_section.hpp"
#include "camera_solve_section.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "tracking_list_model.hpp"
#include "tracking_list_view.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QItemSelectionModel>
#include <QtCore/QScopedValueRollback>
#include <QtGui/QShowEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QPushButton>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace vecto::ui::windows {
MotionTrackerControls::MotionTrackerControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("motionTrackerControls");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(6, 6, 6, 6); layout->setSpacing(3);
  auto* transport = new QHBoxLayout; transport->setObjectName("tracking.transport"); transport->setSpacing(3);
  transport->setContentsMargins(0, 0, 0, 0); layout->addLayout(transport);
  const auto button = [&](QStringView icon, const char* name, const char* label) {
    auto* control = new QPushButton(this);
    control->setObjectName(QString::fromLatin1(name));
    set_icon_button(control, icon, attribute_tooltip(control->objectName()), {19, 19});
    control->setAccessibleName(QString::fromUtf8(label)); control->setFixedSize(28, 28);
    control->setFocusPolicy(Qt::StrongFocus); transport->addWidget(control); return control;
  };
  // Mirrored transport pairs: skip = track the range, step = one frame.
  point_ = button(u"crosshair", "tracking.point", "Point Track"); point_->setCheckable(true);
  surface_ = button(u"square-dashed", "tracking.surface", "Surface Track"); surface_->setCheckable(true);
  reverse_range_ = button(u"skip-back", "tracking.reverse-range", "Track Backward");
  back_ = button(u"step-back", "tracking.back", "Step Back");
  stop_ = button(u"square", "tracking.stop", "Stop");
  forward_ = button(u"step-forward", "tracking.forward", "Step Forward");
  range_ = button(u"skip-forward", "tracking.range", "Track Forward");
  retrack_ = button(u"rotate-cw", "tracking.retrack", "Retrack");
  follow_ = button(u"eye", "tracking.follow", "Follow"); follow_->setCheckable(true);
  transport->addStretch();
  status_ = new QLabel(this); status_->setObjectName("tracking.status");
  // The status wraps, so it reads in full at any inspector width (WRAP-A #15; it was elided).
  status_->setWordWrap(true); status_->setMinimumWidth(0); status_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  QSizePolicy status_policy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  status_policy.setHeightForWidth(true);
  status_->setSizePolicy(status_policy);
  layout->addWidget(status_);
  // Tracks list: compact filter row, then the virtual list.
  auto* filter_row = new QHBoxLayout; filter_row->setContentsMargins(0, 3, 0, 0); filter_row->setSpacing(6);
  filter_ = new QComboBox(this); filter_->setObjectName("tracking.filter");
  // In TrackingListModel::Filter order. "High match error" is the tracker's own match error, "High
  // solve error" the camera solve's reprojection error; "Corrected": tracks with corrections.
  filter_->addItems({QStringLiteral("All tracks"), QStringLiteral("Lost"), QStringLiteral("High match error"), QStringLiteral("Corrected"),
      QStringLiteral("Selected"), QStringLiteral("Points"), QStringLiteral("Surfaces"), QStringLiteral("Erratic"), QStringLiteral("High solve error")});
  filter_->setToolTip(attribute_tooltip(filter_->objectName())); filter_->setAccessibleName(QStringLiteral("Track filter"));
  filter_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  count_ = new QLabel(this); count_->setObjectName("tracking.count"); count_->setToolTip(attribute_tooltip(count_->objectName()));
  filter_row->addWidget(filter_); filter_row->addWidget(count_, 1);
  // Create Null: the selected tracks drive new Nulls under the tracker (spec 4.1, 4.5).
  create_null_ = new QToolButton(this); create_null_->setObjectName("tracking.create-null");
  set_icon_button(create_null_, u"plus", attribute_tooltip(create_null_->objectName()), {17, 17});
  create_null_->setAccessibleName(QStringLiteral("Create Null")); create_null_->setFixedSize(26, 26);
  filter_row->addWidget(create_null_);
  connect(create_null_, &QToolButton::clicked, this, [this] { create_nulls(); });
  // Stabilize: the footage holds the selected tracks' features still (spec 4.7, 7).
  stabilize_ = new QToolButton(this); stabilize_->setObjectName("tracking.stabilize");
  set_icon_button(stabilize_, u"scan", attribute_tooltip(stabilize_->objectName()), {17, 17});
  stabilize_->setAccessibleName(QStringLiteral("Stabilize")); stabilize_->setFixedSize(26, 26);
  filter_row->addWidget(stabilize_);
  connect(stabilize_, &QToolButton::clicked, this, [this] { stabilize(); });
  // Analysis masks and lens (TRACK-002 T2b-1): the section is built on first use (or when the
  // tracker has either), so a tracker's controls stay a fixed, small widget set.
  analysis_toggle_ = new QToolButton(this); analysis_toggle_->setObjectName("tracking.analysis-toggle");
  set_icon_button(analysis_toggle_, u"squares-subtract", attribute_tooltip(analysis_toggle_->objectName()), {17, 17});
  analysis_toggle_->setAccessibleName(QStringLiteral("Analysis Masks, Lens and Camera Solve")); analysis_toggle_->setFixedSize(26, 26);
  analysis_toggle_->setCheckable(true);
  filter_row->addWidget(analysis_toggle_);
  // The same toggle shows the Camera Solve section (TRACK-003: Camera Track, its settings, Solve and
  // the outcome), which also shows by itself on a tracker without tracks or with a solve, so the
  // tracker's controls stay a fixed, small widget set.
  connect(analysis_toggle_, &QToolButton::toggled, this, [this](bool on) {
    if (on) { ensure_analysis(); ensure_solve(); }
    if (analysis_) { analysis_->setVisible(on); if (on) analysis_->refresh(tracker_); }
    refresh();
  });

  layout->addLayout(filter_row);
  model_ = new TrackingListModel(editor_, this);
  model_->failed = [this](QString message) { report(message); };
  model_->edited = [this] { refresh(); changed_(); };
  list_ = new TrackingListView(this); list_->setObjectName("tracking.list");
  list_->setAccessibleName(QStringLiteral("Tracks")); list_->setToolTip(attribute_tooltip(list_->objectName()));
  list_->setModel(model_); list_->setMinimumHeight(150); model_->set_palette_source(list_);
  list_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  auto* header = list_->header();
  header->setStretchLastSection(false); header->setMinimumSectionSize(20);
  header->setSectionResizeMode(TrackingListModel::enabled_column, QHeaderView::Fixed); header->resizeSection(TrackingListModel::enabled_column, 26);
  header->setSectionResizeMode(TrackingListModel::lock_column, QHeaderView::Fixed); header->resizeSection(TrackingListModel::lock_column, 24);
  header->setSectionResizeMode(TrackingListModel::type_column, QHeaderView::Fixed); header->resizeSection(TrackingListModel::type_column, 24);
  header->setSectionResizeMode(TrackingListModel::name_column, QHeaderView::Stretch);
  header->setSectionResizeMode(TrackingListModel::status_column, QHeaderView::Interactive); header->resizeSection(TrackingListModel::status_column, 118);
  header->setSectionResizeMode(TrackingListModel::frames_column, QHeaderView::Interactive); header->resizeSection(TrackingListModel::frames_column, 66);
  header->setSectionResizeMode(TrackingListModel::error_column, QHeaderView::Interactive); header->resizeSection(TrackingListModel::error_column, 76);
  // The camera solve's columns show once the tracker has a solve.
  header->setSectionResizeMode(TrackingListModel::solve_error_column, QHeaderView::Interactive);
  header->resizeSection(TrackingListModel::solve_error_column, 70);
  header->setSectionResizeMode(TrackingListModel::landmark_column, QHeaderView::Interactive);
  header->resizeSection(TrackingListModel::landmark_column, 76);
  header->setSortIndicator(-1, Qt::AscendingOrder);
  layout->addWidget(list_, 1);
  // The selected tracks' Enabled and Key Smooth, then their attach offset, under the list.
  track_row_ = new TrackingTrackRow(editor_, [this] { refresh(); changed_(); }, [this](QString message) { report(message); }, this);
  layout->addWidget(track_row_);
  attach_ = new TrackingAttachRow(editor_, [this] { changed_(); }, [this](QString message) { report(message); }, this);
  layout->addWidget(attach_);

  const auto finish = [this](const core::ActionResult& result) {
    if (!result.ok) editor_.tracking.status(result.message);
    refresh(); changed_();
  };
  connect(point_, &QPushButton::clicked, this, [this](bool checked) {
    if (!checked) { editor_.tracking.disarm(); refresh(); changed_(); } else arm_point();
  });
  connect(surface_, &QPushButton::clicked, this, [this](bool checked) {
    if (!checked) { editor_.tracking.disarm(); refresh(); changed_(); } else arm_surface();
  });
  connect(range_, &QPushButton::clicked, this, [this, finish] { finish(editor_.tracking.start(tracker_)); });
  connect(reverse_range_, &QPushButton::clicked, this, [this, finish] { finish(editor_.tracking.start(tracker_, -1)); });
  connect(back_, &QPushButton::clicked, this, [this, finish] { finish(editor_.tracking.start(tracker_, -1, true)); });
  connect(forward_, &QPushButton::clicked, this, [this, finish] { finish(editor_.tracking.start(tracker_, 1, true)); });
  connect(stop_, &QPushButton::clicked, this, [this] { editor_.tracking.stop(); refresh(); });
  connect(retrack_, &QPushButton::clicked, this, [this] { retrack(); });
  // A Lost or older-than-key status cell navigates to the track's first problem frame; a Lock
  // cell toggles the lock.
  connect(list_, &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
    if (!index.isValid()) return;
    if (index.column() == TrackingListModel::lock_column) { toggle_locked(model_->id_at(index.row())); return; }
    if (index.column() != TrackingListModel::status_column) return;
    const auto status = model_->status_at(index.row());
    if (status == TrackingListModel::Status::lost || status == TrackingListModel::Status::older) go_to_problem(model_->id_at(index.row()));
  });
  list_->key_enabled = [this](int row) { key_enabled(model_->id_at(row)); };
  connect(follow_, &QPushButton::toggled, this, [this](bool value) { editor_.tracking.follow = value; });
  connect(filter_, &QComboBox::currentIndexChanged, this, [this](int index) {
    model_->set_filter(static_cast<TrackingListModel::Filter>(index)); selection_stale_ = true; refresh();
  });
  // A reset (sort, filter, refresh) drops Qt's selection: re-apply it by track ID at once,
  // so the list and the canvas never disagree.
  connect(model_, &QAbstractItemModel::modelReset, this, [this] { apply_selection(); });
  connect(list_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { list_selection_changed(); });
  connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& current) {
    if (!syncing_ && current.isValid()) current_ = model_->id_at(current.row());
  });
  list_->toggle_enabled = [this] { toggle_selected_enabled(); };
  list_->erase = [this] { erase_selected(); };
  list_->rename = [this] { rename_selected(); };
  // Escape in the list ends Point mode first (as on the canvas), then clears the selection.
  list_->clear_selection = [this] {
    if (editor_.tracking.armed_footage()) { editor_.tracking.disarm(); refresh(); changed_(); } else clear_selection();
  };
  list_->go_to_problem = [this] {
    const auto current = list_->currentIndex();
    if (current.isValid()) go_to_problem(model_->id_at(current.row()));
  };
  list_->context_menu = [this](QPoint at) {
    QMenu menu(this);
    const auto action = [&](const char* name, const QString& text, auto handler) {
      auto* entry = menu.addAction(text); entry->setObjectName(QString::fromLatin1(name));
      entry->setToolTip(attribute_tooltip(entry->objectName()));
      connect(entry, &QAction::triggered, this, handler);
      return entry;
    };
    // Add: a new Point or Surface track (the transport row's modes).
    const bool ready = point_->isEnabled();
    action("tracking.list.add-point", QStringLiteral("Add Point Track"), [this] { arm_point(); })->setEnabled(ready);
    action("tracking.list.add-surface", QStringLiteral("Add Surface Track"), [this] { arm_surface(); })->setEnabled(ready);
    if (list_selection().empty()) { menu.exec(at); return; }
    menu.addSeparator();
    action("tracking.list.enable", QStringLiteral("Enable"), [this] { set_selected_enabled(true); });
    action("tracking.list.disable", QStringLiteral("Disable"), [this] { set_selected_enabled(false); });
    action("tracking.list.lock", QStringLiteral("Lock"), [this] { set_selected_locked(true); });
    action("tracking.list.unlock", QStringLiteral("Unlock"), [this] { set_selected_locked(false); });
    action("tracking.list.rename", QStringLiteral("Rename…"), [this] { rename_selected(); });
    menu.addSeparator();
    const auto clicked = list_->indexAt(list_->viewport()->mapFromGlobal(at));
    const auto track = model_->id_at((clicked.isValid() ? clicked : list_->currentIndex()).row());
    action("tracking.list.problem", QStringLiteral("Go to Problem\tG"), [this, track] { go_to_problem(track); });
    action("tracking.list.retrack", QStringLiteral("Retrack"), [this] { retrack(); });
    action("tracking.list.reset-attach", QStringLiteral("Reset Attach Offset"), [this] { reset_attach_selected(); });
    action("tracking.list.create-null", QStringLiteral("Create Null"), [this] { create_nulls(); });
    // Make Manual: automatic tracks stay through Camera Track re-runs and Delete Automatic Tracks.
    const auto* intent = editor_.session.document().motion_tracking.find(tracker_);
    const auto selection = list_selection();
    const bool automatic = intent && std::ranges::any_of(selection, [&](const core::Uuid& id) {
      const auto* point = intent->points.find(id); return point && point->automatic; });
    action("tracking.list.make-manual", QStringLiteral("Make Manual"), [this] {
      const auto result = editor_.tracking.make_manual(tracker_, list_selection());
      if (!result.ok) report(QString::fromStdString(result.message));
      refresh(); changed_();
    })->setEnabled(automatic);
    action("tracking.list.stabilize", QStringLiteral("Stabilize"), [this] { stabilize(); });
    menu.addSeparator();
    action("tracking.list.delete", QStringLiteral("Delete"), [this] { erase_selected(); });
    menu.exec(at);
  };
  refresh();
}
void MotionTrackerControls::showEvent(QShowEvent* event) {
  QWidget::showEvent(event); refresh();
}
void MotionTrackerControls::show_status() {
  // Derived from the current document (undo/redo safe), not left from the last job.
  const auto message = tracker_.empty() ? std::string{"No footage — place this tracker inside a video"} : editor_.tracking.status_text(tracker_);
  const auto text = QString::fromStdString(message);
  if (status_->text() != text) { status_->setText(text); status_->setToolTip(text); status_->setAccessibleName(text); }
  // At least two lines reserved (top-aligned): the progress and status messages that alternate while tracking or
  // playing keep the Tracks list below in place; only a longer message grows it (WRAP-A fix #15).
  const int reserved = 2 * status_->fontMetrics().lineSpacing() + status_->contentsMargins().top() + status_->contentsMargins().bottom();
  if (status_->minimumHeight() != reserved) status_->setMinimumHeight(reserved);
}
void MotionTrackerControls::report(const QString& message) {
  editor_.tracking.status(message.toStdString());
  show_status(); // also from inside a model edit (setData), where a full refresh must wait
  if (failed_) failed_(message);
}
std::vector<core::Uuid> MotionTrackerControls::list_selection() const {
  auto rows = list_->selectionModel()->selectedRows();
  std::ranges::sort(rows, {}, &QModelIndex::row);
  std::vector<core::Uuid> ids; ids.reserve(std::size_t(rows.size()));
  for (const auto& row : rows) ids.push_back(model_->id_at(row.row()));
  return ids;
}
void MotionTrackerControls::list_selection_changed() {
  if (syncing_ || tracker_.empty()) return;
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  const auto began = std::chrono::steady_clock::now();
  // Rows hidden by the filter keep their selection (constant-time row lookup); visible
  // rows follow the list.
  auto ids = list_selection();
  for (const auto id : editor_.tracking.selected_tracks(tracker_)) if (!model_->row_of(id)) ids.push_back(id);
  editor_.tracking.select_tracks(tracker_, std::move(ids));
  applied_selection_ = editor_.tracking.selection_revision();
  const auto synced = std::chrono::steady_clock::now();
  refresh();
  const auto refreshed = std::chrono::steady_clock::now();
  if (selection_changed) selection_changed(); else changed_();
  const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
  if (profile) std::fprintf(stderr, "tracking list selection: %zu selected of %zu, %.3f ms (sync %.3f, panel %.3f, canvas %.3f)\n",
      editor_.tracking.selected_tracks(tracker_).size(), model_->total(), ms(began, std::chrono::steady_clock::now()), ms(began, synced),
      ms(synced, refreshed), ms(refreshed, std::chrono::steady_clock::now()));
}
void MotionTrackerControls::apply_selection() {
  const QSignalBlocker block(list_->selectionModel());
  const QScopedValueRollback guard(syncing_, true);
  QItemSelection selection;
  int begin = -1;
  const auto rows = model_->rowCount();
  for (int row = 0; row <= rows; ++row) {
    const bool selected = row < rows && editor_.tracking.track_selected(tracker_, model_->id_at(row));
    if (selected && begin < 0) begin = row;
    if (!selected && begin >= 0) {
      selection.select(model_->index(begin, 0), model_->index(row - 1, TrackingListModel::column_count - 1)); begin = -1;
    }
  }
  list_->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
  // The current row (arrow keys, Shift ranges, Space) follows its track too.
  if (const auto row = current_.empty() ? std::nullopt : model_->row_of(current_))
    list_->selectionModel()->setCurrentIndex(model_->index(*row, TrackingListModel::name_column), QItemSelectionModel::NoUpdate);
  list_->viewport()->update();
  applied_selection_ = editor_.tracking.selection_revision(); selection_stale_ = false;
}
void MotionTrackerControls::clear_selection() {
  // Escape clears every selected track, including rows the filter hides.
  if (tracker_.empty()) return;
  editor_.tracking.select_tracks(tracker_, {});
  refresh();
  if (selection_changed) selection_changed(); else changed_();
}
void MotionTrackerControls::rename_selected() {
  const auto ids = list_selection();
  if (ids.empty()) return;
  if (ids.size() == 1) {
    if (const auto row = model_->row_of(ids.front())) list_->edit(model_->index(*row, TrackingListModel::name_column));
    return;
  }
  const auto name = prompt_text(this, QStringLiteral("Rename Tracks"),
      QStringLiteral("Base name — the %1 tracks become “Name 1” to “Name %1”").arg(ids.size()), QStringLiteral("Point"),
      QStringLiteral("Rename"), QStringLiteral("tracking.rename"));
  if (!name || name->trimmed().isEmpty()) return;
  const auto result = editor_.tracking.rename(tracker_, ids, name->trimmed().toStdString());
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::set_selected_enabled(bool enabled) {
  const auto result = editor_.tracking.set_enabled(tracker_, list_selection(), enabled);
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::toggle_selected_enabled() {
  const auto ids = list_selection();
  if (ids.empty()) return;
  // Space follows the focused row: enabled rows become disabled and vice versa.
  const auto current = model_->id_at(list_->currentIndex().row());
  // The value shown at the playhead (sampled when animated).
  const auto* tracker = editor_.session.displayed_document().motion_tracking.find(tracker_);
  const auto* point = tracker ? tracker->points.find(current.empty() ? ids.front() : current) : nullptr;
  set_selected_enabled(!(point && point->enabled));
}
void MotionTrackerControls::set_selected_locked(bool locked) {
  const auto result = editor_.tracking.set_locked(tracker_, list_selection(), locked);
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
std::vector<core::Uuid> MotionTrackerControls::clicked_set(core::Uuid track) const {
  if (editor_.tracking.track_selected(tracker_, track)) return list_selection();
  return {track};
}
void MotionTrackerControls::toggle_locked(core::Uuid track) {
  if (tracker_.empty() || track.empty()) return;
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  const auto* point = tracker ? tracker->points.find(track) : nullptr;
  if (!point) return;
  const auto result = editor_.tracking.set_locked(tracker_, clicked_set(track), !point->locked);
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::key_enabled(core::Uuid track) {
  if (tracker_.empty() || track.empty()) return;
  const auto result = editor_.tracking.key_enabled(tracker_, clicked_set(track));
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::erase_selected() {
  const auto ids = list_selection();
  if (ids.empty()) return;
  const auto result = editor_.tracking.erase(tracker_, ids);
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::go_to_problem(core::Uuid track) {
  if (tracker_.empty() || track.empty()) return;
  const auto result = editor_.tracking.go_to_problem(tracker_, track);
  if (!result.ok) editor_.tracking.status(result.message);
  refresh(); changed_();
}
void MotionTrackerControls::retrack() {
  const auto result = editor_.tracking.retrack(tracker_);
  if (!result.ok) editor_.tracking.status(result.message);
  refresh(); changed_();
}
void MotionTrackerControls::ensure_analysis() {
  if (analysis_) return;
  analysis_ = new TrackingAnalysisSection(editor_, [this] { refresh(); changed_(); }, [this](QString message) { report(message); }, this);
  auto* column = static_cast<QVBoxLayout*>(layout());
  column->insertWidget(column->indexOf(attach_) + 1, analysis_);
}
void MotionTrackerControls::ensure_solve() {
  if (solve_) return;
  solve_ = new CameraSolveSection(editor_, [this] { refresh(); changed_(); }, [this](QString message) { report(message); }, this);
  auto* column = static_cast<QVBoxLayout*>(layout());
  column->insertWidget(column->indexOf(attach_) + 1, solve_);
}
void MotionTrackerControls::reset_attach_selected() {
  std::vector<core::TrackingCommands::AttachEdit> edits;
  for (const auto id : list_selection()) { edits.push_back({id, 0, 0.}); edits.push_back({id, 1, 0.}); }
  if (edits.empty()) return;
  const auto result = editor_.tracking.edit_attach(tracker_, edits, "Reset Attach Offset");
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::refresh() {
  const auto& document = editor_.session.document();
  footage_ = {}; tracker_ = {};
  if (const auto selected = editor_.session.inspected_selection().primary)
    if (const auto* tracker = document.motion_tracking.find(*selected)) {
      tracker_ = tracker->owner; footage_ = document.motion_tracking.footage(tracker_);
    }
  const auto& progress = editor_.tracking.progress();
  const auto* tracker = document.motion_tracking.find(tracker_);
  const auto* image = document.raster.find_image(footage_);
  const bool available = editor_.tracking.available();
  const bool compatible = image && (tracker->points.empty() || image->digest == tracker->source.digest);
  const bool ready = available && compatible && !progress.running;
  point_->setEnabled(ready); surface_->setEnabled(ready);
  for (auto* button : {range_, reverse_range_, back_, forward_, retrack_}) button->setEnabled(ready && !tracker->points.empty());
  stop_->setEnabled(progress.running && progress.tracker == tracker_);
  for (auto* button : {point_, surface_, range_, reverse_range_, back_, forward_, retrack_}) button->setToolTip(available ? attribute_tooltip(button->objectName()) :
      QString::fromStdString(editor_.tracking.unavailable_reason()));
  const QSignalBlocker follow_block(follow_), point_block(point_), surface_block(surface_);
  follow_->setChecked(editor_.tracking.follow);
  const bool armed = editor_.tracking.armed_footage() == std::optional{footage_} && !footage_.empty();
  point_->setChecked(armed && !editor_.tracking.surface_armed());
  surface_->setChecked(armed && editor_.tracking.surface_armed());
  show_status();
  const bool solved = tracker && tracker->solve;
  list_->setColumnHidden(TrackingListModel::solve_error_column, !solved);
  list_->setColumnHidden(TrackingListModel::landmark_column, !solved);
  if (!syncing_) {
    const QScopedValueRollback guard(syncing_, true);
    model_->refresh(tracker_);
    if (model_->filter() == TrackingListModel::Filter::selected && applied_selection_ != editor_.tracking.selection_revision())
      model_->set_filter(TrackingListModel::Filter::selected);
  }
  if (const bool outside = applied_selection_ != editor_.tracking.selection_revision(); selection_stale_ || outside) {
    apply_selection();
    // A selection made outside the list (canvas markers, their menu's Show in Tracks List) is revealed in it.
    if (outside)
      if (const auto& ids = editor_.tracking.selected_tracks(tracker_); !ids.empty())
        if (const auto row = model_->row_of(ids.front())) list_->scrollTo(model_->index(*row, TrackingListModel::name_column));
  }
  count_->setText(model_->total() ? QStringLiteral("%1 of %2").arg(model_->rowCount()).arg(model_->total()) : QString());
  const auto selected = tracker_.empty() ? std::vector<core::Uuid>{} : editor_.tracking.selected_tracks(tracker_);
  // The Enabled/Key Smooth row acts on the same tracks as the list's Enabled checkbox and menu:
  // the selected tracks with a visible row.
  track_row_->refresh(tracker_, tracker_.empty() ? std::vector<core::Uuid>{} : model_->visible_selection());
  attach_->refresh(tracker_, selected);
  // A tracker with analysis inputs shows them.
  const auto* intent = editor_.session.document().motion_tracking.find(tracker_);
  if (intent && (!intent->masks.empty() || intent->lens.known) && !analysis_toggle_->isChecked()) analysis_toggle_->setChecked(true);
  if (analysis_ && analysis_->isVisible()) analysis_->refresh(tracker_);
  // Camera Solve: shown with the analysis inputs, and by itself on a tracker without tracks (Camera
  // Track is its first step), with a solve (or one running) or with a saved solve dropped on load (its
  // summary says to solve again).
  const bool solve_shown = analysis_toggle_->isChecked() ||
      (intent && (intent->points.empty() || intent->solve || intent->stale_solve || editor_.tracking.camera_running()));
  if (solve_shown) ensure_solve();
  if (solve_) { solve_->setVisible(solve_shown); if (solve_shown) solve_->refresh(tracker_); }
  // The selected surfaces' motion model, region and exclusion, built when a surface is first
  // selected (point-only trackers carry no extra widgets).
  if (!surface_row_ && std::ranges::any_of(selected, [&](core::Uuid id) {
        const auto* point = tracker ? tracker->points.find(id) : nullptr; return point && point->is_surface(); })) {
    surface_row_ = new TrackingSurfaceRow(editor_, [this] { refresh(); changed_(); }, [this](QString message) { report(message); }, this);
    auto* column = static_cast<QVBoxLayout*>(layout());
    column->insertWidget(column->indexOf(attach_) + 1, surface_row_);
  }
  if (surface_row_) surface_row_->refresh(tracker_, selected);
  create_null_->setEnabled(!selected.empty());
  create_null_->setToolTip(selected.empty() ? QStringLiteral("Create Null — select one or more tracks first")
                                            : attribute_tooltip(create_null_->objectName()));
  stabilize_->setEnabled(!selected.empty());
  stabilize_->setToolTip(attribute_tooltip(selected.empty() ? QStringLiteral("tracking.stabilize.no-selection") : stabilize_->objectName()));
}
void MotionTrackerControls::arm_point() {
  if (const auto result = editor_.tracking.arm(tracker_); !result.ok) editor_.tracking.status(result.message);
  refresh(); changed_();
}
void MotionTrackerControls::arm_surface() {
  if (const auto result = editor_.tracking.arm_surface(tracker_); !result.ok) editor_.tracking.status(result.message);
  refresh(); changed_();
}
void MotionTrackerControls::stabilize() {
  const auto result = editor_.tracking.stabilize(tracker_);
  if (!result.ok) report(QString::fromStdString(result.message));
  refresh(); changed_();
}
void MotionTrackerControls::create_nulls() {
  const auto result = editor_.tracking.create_nulls(tracker_);
  editor_.tracking.status(result.message);
  refresh(); changed_();
}
} // namespace vecto::ui::windows
