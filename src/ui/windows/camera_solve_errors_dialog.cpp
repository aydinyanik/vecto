// Solve Errors: the camera solve's error inspector (TRACK-004 T4c; spec 11.5).
#include "camera_solve_errors_dialog.hpp"
#include "attribute_tooltips.hpp"
#include "camera_solve_error_plot.hpp"
#include "tracking_solve_residuals.hpp"
#include "vecto/core/camera_solve_errors.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include <QtGui/QCursor>
#include <QtGui/QKeyEvent>
#include <QtGui/QKeySequence>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtCore/QTimer>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString px(double value) { return QString::number(value, 'f', 2) + QStringLiteral(" px"); }
} // namespace

CameraSolveErrorsDialog::CameraSolveErrorsDialog(QWidget* parent, core::EditorServices& editor, core::Uuid tracker, std::function<void()> changed)
    : ProductDialog(parent, QStringLiteral("Solve Errors"),
          QStringLiteral("Where the camera solve fits badly: click a spike to go to that frame and select the tracks that raise it, disable "
                         "their bad stretch (B; D for this frame only, Shift+D to the track's end), then Refine."),
          DialogTone::info, u"activity"),
      editor_(editor), tracker_(tracker), changed_(std::move(changed)), session_generation_(editor.session.document_session_generation()) {
  setObjectName(QStringLiteral("tracking.solve-errors"));
  setModal(false);
  setAttribute(Qt::WA_DeleteOnClose);
  layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
  auto* body = new QWidget;
  auto* column = new QVBoxLayout(body); column->setContentsMargins(0, 0, 0, 0); column->setSpacing(6);
  summary_ = new QLabel(body); summary_->setObjectName(QStringLiteral("tracking.solve-errors.summary"));
  summary_->setWordWrap(true); summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  column->addWidget(summary_);
  plot_ = new CameraSolveErrorPlot(body);
  plot_->setToolTip(QString());
  plot_->setWhatsThis(attribute_tooltip(plot_->objectName()));
  plot_->clicked = [this](std::size_t camera, std::optional<core::Uuid> track) { jump(camera, track); };
  plot_->context = [this](std::size_t camera, std::optional<core::Uuid> track) { context(camera, track); };
  column->addWidget(plot_, 1);
  readout_ = new QLabel(body); readout_->setObjectName(QStringLiteral("tracking.solve-errors.readout"));
  readout_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  readout_->setWordWrap(true);  // a long readout wraps instead of widening the dialog
  readout_->setText(QStringLiteral("Point at a frame or a track's point for its numbers."));
  plot_->hovered = [this](const QString& text) {
    readout_->setText(text.isEmpty() ? QStringLiteral("Point at a frame or a track's point for its numbers.") : text);
  };
  column->addWidget(readout_);
  auto* row = new QHBoxLayout; row->setSpacing(6);
  const auto button = [&](QPushButton*& target, const QString& text, const QString& name) {
    target = new QPushButton(text, body); target->setObjectName(name);
    target->setToolTip(attribute_tooltip(name)); target->setAutoDefault(false);
    row->addWidget(target);
  };
  button(disable_, QStringLiteral("Disable Observation"), QStringLiteral("tracking.solve-errors.disable"));
  button(disable_run_, QStringLiteral("Disable Bad Run"), QStringLiteral("tracking.solve-errors.disable-run"));
  button(disable_end_, QStringLiteral("Disable to Track End"), QStringLiteral("tracking.solve-errors.disable-to-end"));
  row->addStretch(1);
  button(refine_, QStringLiteral("Refine"), QStringLiteral("tracking.solve-errors.refine"));
  column->addLayout(row);
  status_ = new QLabel(body); status_->setObjectName(QStringLiteral("tracking.solve-errors.status"));
  status_->setWordWrap(true); status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  column->addWidget(status_);
  add_body(body);
  using Extent = core::TrackingCommands::DisableExtent;
  connect(disable_, &QPushButton::clicked, this, [this] { disable(Extent::observation); });
  connect(disable_run_, &QPushButton::clicked, this, [this] { disable(Extent::bad_run); });
  connect(disable_end_, &QPushButton::clicked, this, [this] { disable(Extent::to_end); });
  connect(refine_, &QPushButton::clicked, this, [this] { refine(); });
  add_cancel_button(QStringLiteral("Close"));
  set_default_button(nullptr);
  for (auto* b : findChildren<QPushButton*>()) b->setAutoDefault(false);
  resize(980, 640);
  watch_ = new QTimer(this); watch_->setInterval(150);
  connect(watch_, &QTimer::timeout, this, [this] {
    if (!editor_.session.document_open() || editor_.session.document_session_generation() != session_generation_) { close(); return; }
    refresh();
  });
  watch_->start();
  refresh();
  plot_->setFocus();
}

std::optional<std::size_t> CameraSolveErrorsDialog::displayed_camera() const {
  const auto& document = editor_.session.document();
  const auto* tracker = document.motion_tracking.find(tracker_);
  if (!tracker || !tracker->solve) return std::nullopt;
  const auto plate = core::displayed_source_plate(editor_.frame.scene(), document.motion_tracking.footage(tracker_));
  const auto* camera = plate ? core::solved_camera_at(*tracker->solve, plate->frame.pts) : nullptr;
  if (!camera) return std::nullopt;
  return std::size_t(camera - tracker->solve->cameras.data());
}

void CameraSolveErrorsDialog::refresh() {
  const auto& document = editor_.session.document();
  const auto* tracker = document.motion_tracking.find(tracker_);
  const auto errors = tracker ? tracking_solve_errors(editor_, tracker_) : nullptr;
  const auto residuals = errors ? tracking_solve_residuals(editor_, tracker_) : TrackingSolveResiduals{};
  State state;
  state.solve = errors.get(); state.disabled = residuals.disabled.get(); state.edited = residuals.edited.get();
  if (tracker) state.selected = editor_.tracking.selected_tracks(tracker_);
  state.current = displayed_camera();
  state.history = editor_.session.history_revision();
  state.running = editor_.tracking.camera_running();
  state.outdated = tracker && editor_.tracking.camera_solve_outdated(tracker_);
  if (refining_ && !state.running) {
    // The Refine started here ended: its outcome (or why nothing was accepted) replaces "Refining…".
    const auto after = tracker ? tracker->solve : nullptr;
    if (after && after != refining_) {
      const auto peak = [](const core::CameraSolve& solve) {
        const core::SolvedCamera* worst{};
        for (const auto& c : solve.cameras) if (!worst || c.error > worst->error) worst = &c;
        return worst;
      };
      const auto* before_peak = peak(*refining_);
      const auto* after_peak = peak(*after);
      const auto frames = editor_.tracking.solved_timeline_frames(tracker_);
      const auto label = [&](const core::SolvedCamera* c) {
        if (!c) return QStringLiteral("—");
        const auto index = std::size_t(c - after->cameras.data());
        return after_peak == c && index < frames.size() && frames[index] >= 0 ? QString::number(frames[index]) : QStringLiteral("—");
      };
      QString text = QStringLiteral("Refined: RMS %1 → %2 · peak frame RMS %3 → %4 (frame %5) · %6/%7 frames")
          .arg(px(refining_->diagnostics.rms), px(after->diagnostics.rms), px(before_peak ? before_peak->error : 0), px(after_peak ? after_peak->error : 0),
               label(after_peak)).arg(after->diagnostics.solved_frames).arg(after->diagnostics.frames);
      if (!after->unsolved.empty()) text += QStringLiteral(" · %1 unsolved").arg(after->unsolved.size());
      if (!core::camera_solve_published(after->outcome)) text += QStringLiteral(" · ") + QString::fromStdString(std::string(core::camera_solve_outcome_label(after->outcome)));
      status_->setText(text);
    } else {
      status_->setText(QString::fromStdString(editor_.tracking.progress().message));
    }
    refining_.reset();
  }
  if (state == shown_ && plot_->data().errors == errors) return;
  shown_ = state;
  CameraSolveErrorPlot::Data data;
  data.errors = errors; data.disabled = residuals.disabled; data.edited = residuals.edited; data.tracks = state.selected; data.current = state.current;
  if (errors) data.frames = editor_.tracking.solved_timeline_frames(tracker_);
  for (const auto id : data.tracks) {
    const auto* point = tracker ? tracker->points.find(id) : nullptr;
    data.names.push_back(point ? point->name : std::string("(deleted)"));
  }
  const bool ready = tracker && errors && !state.running && !document.effective_lock(tracker_, core::LockScope::full_branch);
  disable_->setEnabled(ready && !state.selected.empty() && state.current.has_value());
  disable_run_->setEnabled(disable_->isEnabled());
  disable_end_->setEnabled(disable_->isEnabled());
  refine_->setEnabled(ready);
  if (!tracker) summary_->setText(QStringLiteral("This Motion Tracker was deleted."));
  else if (!errors || errors->frames.empty()) summary_->setText(QStringLiteral("No camera solve yet: run Camera Track or Solve."));
  else {
    std::size_t above{}, worst{};
    for (std::size_t c = 0; c < errors->frames.size(); ++c) {
      above += errors->frames[c].rms > errors->warning;
      if (errors->frames[c].rms > errors->frames[worst].rms) worst = c;
    }
    const auto label = worst < data.frames.size() && data.frames[worst] >= 0 ? QString::number(data.frames[worst]) : QStringLiteral("—");
    QString text = QStringLiteral("RMS %1 over %2 solved frames · %3 frames above %4 · worst frame %5 (RMS %6) · high error above %7")
                       .arg(px(errors->solve->diagnostics.rms)).arg(errors->frames.size()).arg(above).arg(px(errors->warning))
                       .arg(label, px(errors->frames[worst].rms), px(errors->high));
    if (const auto unsolved = errors->solve->unsolved.size())
      text += QStringLiteral(" · %1 unsolved (no camera passed the registration gate: gaps in the curve; the Solved Camera holds there)").arg(unsolved);
    if (errors->weak) text += QStringLiteral(" · %1 frames below the registration gate (fewer than %2 inliers, marked ▲)").arg(errors->weak).arg(core::kCameraSolveFrameInliers);
    if (residuals.refused) text += QStringLiteral(" · residual lines exceed the memory budget (not drawn)");
    if (state.outdated) {
      const auto disabled = residuals.disabled ? residuals.disabled->entries.size() : 0, edited = residuals.edited ? residuals.edited->entries.size() : 0;
      text += QStringLiteral("\nOutdated: the tracks changed since this solve");
      if (disabled) text += QStringLiteral(" · %1 of its observations disabled (crossed out, dashed)").arg(disabled);
      if (edited) text += QStringLiteral(" · %1 edited (boxed, dotted; residuals show the solved positions)").arg(edited);
      text += QStringLiteral(" — Refine to re-solve.");
    }
    summary_->setText(text);
  }
  plot_->set_data(std::move(data));
}

void CameraSolveErrorsDialog::report(const QString& message) {
  status_->setText(message);
  if (changed_) changed_();
  refresh();
}
QString CameraSolveErrorsDialog::status_text() const { return status_->text(); }

void CameraSolveErrorsDialog::jump(std::size_t camera, std::optional<core::Uuid> track) {
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  const auto errors = tracking_solve_errors(editor_, tracker_);
  if (!tracker || !errors || camera >= errors->frames.size()) return;
  const auto moved = editor_.tracking.go_to_solved_frame(tracker_, errors->solve->cameras[camera].pts);
  auto tracks = track ? std::vector<core::Uuid>{*track} : core::solve_frame_worst_tracks(*errors, camera);
  std::erase_if(tracks, [&](core::Uuid id) { return !tracker->points.find(id); });
  editor_.tracking.select_tracks(tracker_, tracks);
  if (!moved.ok) return report(QString::fromStdString(moved.message));
  if (track) return report(QStringLiteral("Selected the track on this frame."));
  // What raises the spike: the inliers above the high threshold (outliers there are already ignored by the solve).
  std::size_t above{}, ignored{};
  for (const auto& entry : errors->on(camera)) if (entry.error > errors->high) (entry.inlier ? above : ignored) += 1;
  const auto count = tracks.size() == 1 ? QStringLiteral("1 track") : QStringLiteral("%1 tracks").arg(tracks.size());
  QString text = above ? QStringLiteral("Selected %1 whose observations raise this frame (inliers above %2).").arg(count, px(errors->high))
                       : QStringLiteral("Selected %1: no inlier here is above %2 (the worst shown).").arg(count, px(errors->high));
  if (ignored) text += ignored == 1 ? QStringLiteral(" 1 observation above it is an outlier the solve already ignores (hollow).")
                                    : QStringLiteral(" %1 observations above it are outliers the solve already ignores (hollow).").arg(ignored);
  if (!above && errors->frames[camera].rms > errors->warning)
    text += QStringLiteral(" No single track stands out: check the Residual Heat for a lens or rolling-shutter pattern.");
  report(text);
}

bool CameraSolveErrorsDialog::disable(core::TrackingCommands::DisableExtent extent) {
  const auto errors = tracking_solve_errors(editor_, tracker_);
  const auto camera = displayed_camera();
  if (!errors || !camera) { report(QStringLiteral("The playhead is not on a solved frame of this tracker.")); return false; }
  const auto& tracks = editor_.tracking.selected_tracks(tracker_);
  if (tracks.empty()) { report(QStringLiteral("Select the tracks to disable (click a spike or a track's point).")); return false; }
  const auto result = editor_.tracking.disable_observations(tracker_, tracks, errors->solve->cameras[*camera].pts, extent);
  report(QString::fromStdString(result.ok ? editor_.tracking.progress().message : result.message));
  return result.ok;
}

bool CameraSolveErrorsDialog::refine() {
  const auto* tracker = editor_.session.document().motion_tracking.find(tracker_);
  if (!tracker) return false;
  const auto before = tracker->solve;
  const auto result = editor_.tracking.solve_camera(tracker_, true);
  if (result.ok) refining_ = before;
  report(QString::fromStdString(result.ok ? std::string("Refining from the accepted solve…") : result.message));
  return result.ok;
}

void CameraSolveErrorsDialog::context(std::size_t camera, std::optional<core::Uuid> track) {
  const auto errors = tracking_solve_errors(editor_, tracker_);
  if (!errors || camera >= errors->frames.size()) return;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("tracking.solve-errors.menu"));
  menu.setToolTipsVisible(true);
  const auto pts = errors->solve->cameras[camera].pts;
  // The clicked track (with the selection when it holds it), else the selection, else the frame's worst tracks.
  auto tracks = track ? tracking_repair_tracks(editor_, tracker_, *track) : editor_.tracking.selected_tracks(tracker_);
  if (tracks.empty()) tracks = core::solve_frame_worst_tracks(*errors, camera);
  using Extent = core::TrackingCommands::DisableExtent;
  const auto add = [&](const QString& text, const QString& name, const QKeySequence& keys, Extent extent) {
    auto* action = menu.addAction(text);
    action->setObjectName(name); action->setToolTip(attribute_tooltip(name)); action->setShortcut(keys);
    action->setEnabled(!tracks.empty() && !editor_.tracking.camera_running());
    connect(action, &QAction::triggered, this, [this, tracks, pts, extent] {
      (void)editor_.tracking.go_to_solved_frame(tracker_, pts);
      editor_.tracking.select_tracks(tracker_, tracks);
      const auto result = editor_.tracking.disable_observations(tracker_, tracks, pts, extent);
      report(QString::fromStdString(result.ok ? editor_.tracking.progress().message : result.message));
    });
  };
  auto* go = menu.addAction(QStringLiteral("Go to Frame"));
  go->setObjectName(QStringLiteral("tracking.solve-errors.menu.go"));
  connect(go, &QAction::triggered, this, [this, camera, track] { jump(camera, track); });
  menu.addSeparator();
  add(tracks.size() > 1 ? QStringLiteral("Disable %1 Observations").arg(tracks.size()) : QStringLiteral("Disable Observation"),
      QStringLiteral("tracking.solve.menu.disable"), QKeySequence(Qt::Key_D), Extent::observation);
  add(QStringLiteral("Disable Bad Run"), QStringLiteral("tracking.solve.menu.disable-run"), QKeySequence(Qt::Key_B), Extent::bad_run);
  add(QStringLiteral("Disable to Track End"), QStringLiteral("tracking.solve.menu.disable-to-end"), QKeySequence(Qt::SHIFT | Qt::Key_D), Extent::to_end);
  menu.exec(QCursor::pos());
}

void CameraSolveErrorsDialog::keyPressEvent(QKeyEvent* event) {
  using Extent = core::TrackingCommands::DisableExtent;
  const bool plain = !(event->modifiers() & ~Qt::KeypadModifier), shift = event->modifiers().testFlag(Qt::ShiftModifier);
  if (event->key() == Qt::Key_D && !(event->modifiers() & ~Qt::ShiftModifier & ~Qt::KeypadModifier)) {
    disable(shift ? Extent::to_end : Extent::observation);
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_B && plain) {
    disable(Extent::bad_run);
    event->accept();
    return;
  }
  ProductDialog::keyPressEvent(event);
}

CameraSolveErrorsDialog* open_solve_errors(QWidget* parent, core::EditorServices& editor, core::Uuid tracker, std::function<void()> changed) {
  const auto key = QString::fromStdString(tracker.text());
  for (auto* child : parent->findChildren<QDialog*>(QStringLiteral("tracking.solve-errors"), Qt::FindDirectChildrenOnly))
    if (auto* existing = dynamic_cast<CameraSolveErrorsDialog*>(child); existing && existing->property("tracker").toString() == key) {
      existing->show(); existing->raise(); existing->activateWindow();
      return existing;
    }
  auto* dialog = new CameraSolveErrorsDialog(parent, editor, tracker, std::move(changed));
  dialog->setProperty("tracker", key);
  dialog->show();
  return dialog;
}
} // namespace vecto::ui::windows
