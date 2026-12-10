#include "motion_bake_dialog.hpp"
#include "window_header.hpp"
#include "attribute_help.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_commands.hpp"

namespace vecto::ui::windows {

MotionBakeDialog::MotionBakeDialog(core::EditorServices& editor, core::MotionBakeRequest request,
    std::function<void(const core::ActionResult&)> changed, QWidget* parent)
  : QDialog(parent), editor_(editor), changed_(std::move(changed)), request_(std::move(request)) {
  const bool features = request_.feature_aware;
  setObjectName(QStringLiteral("motionBakeDialog"));
  setWindowTitle(features ? QStringLiteral("Bake Motion to Editable Keys") : QStringLiteral("Bake Motion to Frame Keys"));
  setModal(true); setStyleSheet(product_theme()); resize(680, 600);
  auto* layout = new QVBoxLayout(this);
  auto* warning = new QLabel(features ? QStringLiteral(
      "Original keys and critical features are preserved. Adjust detail, compare curves, then apply.") :
      QStringLiteral("Frame-sampled approximation. Both profiles and connected tails are replaced; Undo restores them."), this);
  warning->setWordWrap(true); layout->addWidget(warning);
  auto* quality = new QWidget(this); auto* row = new QHBoxLayout(quality); row->setContentsMargins(0, 0, 0, 0);
  row->addWidget(new QLabel(QStringLiteral("Fewer Keys"), quality));
  detail_ = new QSlider(Qt::Horizontal, quality); detail_->setObjectName(QStringLiteral("motionBakeDetail"));
  detail_->setAccessibleName(QStringLiteral("Bake detail")); detail_->setRange(0, 100); detail_->setSingleStep(1); detail_->setPageStep(10);
  bind_attribute_help(detail_, QStringLiteral("timeline.motion_bake.detail"));
  row->addWidget(detail_, 1); row->addWidget(new QLabel(QStringLiteral("More Detail"), quality));
  error_ = new ui::ScrubbableDoubleSpinBox(quality); error_->setObjectName(QStringLiteral("motionBakeError"));
  error_->setAccessibleName(QStringLiteral("Allowed sampled curve error percent"));
  error_->setFieldLabel(QStringLiteral("Error")); error_->setRange(.01, 5); error_->setDecimals(3); error_->setSuffix(QStringLiteral("%"));
  error_->setSingleStep(.01); error_->setScrubStep(.01); error_->setScrubModifierSteps(.001, .1); error_->setDefaultValue(.1);
  bind_attribute_help(error_, QStringLiteral("timeline.motion_bake.error"));
  error_->setMinimumWidth(120); row->addWidget(error_); quality->setVisible(features); layout->addWidget(quality);
  const double initial = std::isfinite(request_.relative_tolerance)
      ? std::clamp(request_.relative_tolerance, core::kMotionBakeMinRelativeTolerance, core::kMotionBakeMaxRelativeTolerance)
      : core::kMotionBakeRelativeTolerance;
  error_->setValue(initial * 100); detail_->setValue(slider_position(initial));
  connect(detail_, &QSlider::valueChanged, this, [this](int value) {
    numeric_editing_ = false;
    set_tolerance(std::exp(std::lerp(std::log(core::kMotionBakeMaxRelativeTolerance),
        std::log(core::kMotionBakeMinRelativeTolerance), value / 100.0)));
  });
  connect(error_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double percent) {
    if (!numeric_editing_) { numeric_before_ = request_.relative_tolerance; numeric_editing_ = true; }
    set_tolerance(percent / 100);
  });
  connect(error_, &QDoubleSpinBox::editingFinished, this, [this] { numeric_editing_ = false; });
  error_->setEditingCanceledCallback([this] {
    if (numeric_editing_) { numeric_editing_ = false; set_tolerance(numeric_before_); }
  });
  detail_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(detail_, &QWidget::customContextMenuRequested, this, [this](QPoint point) {
    QMenu menu(this); menu.addAction(QStringLiteral("Reset to Default"), [this] {
      ui::run_field_menu_command(detail_, this, [this] { set_tolerance(core::kMotionBakeRelativeTolerance); });
    });
    menu.exec(detail_->mapToGlobal(point));
  });
  tracks_ = new QComboBox(this); tracks_->setObjectName(QStringLiteral("motionBakePreviewTrack"));
  tracks_->setAccessibleName(QStringLiteral("Preview animation track")); layout->addWidget(tracks_);
  preview_ = new MotionBakePreview(this); layout->addWidget(preview_, 2);
  connect(tracks_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (prepared_ && index >= 0) preview_->compare(*prepared_, static_cast<std::size_t>(index));
  });
  summary_ = new QPlainTextEdit(this); summary_->setReadOnly(true);
  summary_->setObjectName(QStringLiteral("motionBakeSummary")); summary_->setAccessibleName(QStringLiteral("Affected bake ranges and accuracy"));
  summary_->setMinimumSize(320, 100); layout->addWidget(summary_, 1);
  status_ = new QLabel(this); status_->setObjectName(QStringLiteral("motionBakeStatus")); status_->setWordWrap(true); layout->addWidget(status_);
  auto* buttons = new QHBoxLayout; layout->addLayout(buttons);
  apply_ = new QPushButton(features ? QStringLiteral("Bake Editable Keys") : QStringLiteral("Bake Frame Samples"), this);
  apply_->setObjectName(QStringLiteral("motionBakeApply")); apply_->setEnabled(false); buttons->addWidget(apply_);
  cancel_ = new QPushButton(QStringLiteral("Cancel"), this); cancel_->setObjectName(QStringLiteral("motionBakeCancel"));
  buttons->addWidget(cancel_); buttons->addStretch();
  bind_attribute_help(apply_, QStringLiteral("timeline.motion_bake.apply"));
  bind_attribute_help(cancel_, QStringLiteral("timeline.motion_bake.cancel"));
  connect(cancel_, &QPushButton::clicked, this, [this] { reject(); });
  connect(apply_, &QPushButton::clicked, this, [this] {
    if (!prepared_ || running_ || restart_) return;
    preview_->clear();
    const auto result = editor_.motion.commit_motion_bake(std::move(*prepared_)); prepared_.reset();
    if (result.ok) { if (changed_) changed_(result); accept(); }
    else { apply_->setEnabled(false); preview_->clear(QStringLiteral("Bake not applied")); status_->setText(QString::fromStdString(result.message)); }
  });
  timer_.setInterval(16); connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
  refresh_timer_.setSingleShot(true); refresh_timer_.setInterval(80);
  connect(&refresh_timer_, &QTimer::timeout, this, [this] {
    if (restart_ && !running_ && !close_when_done_) start_work();
  });
  install_title_bar(*this, {}, true);
  schedule();
}

void MotionBakeDialog::reject() {
  restart_ = false; refresh_timer_.stop();
  if (running_) {
    close_when_done_ = true; worker_.request_stop(); cancel_->setEnabled(false); detail_->setEnabled(false); error_->setEnabled(false);
    status_->setText(QStringLiteral("Cancelling; the document is unchanged.")); return;
  }
  QDialog::reject();
}

void MotionBakeDialog::closeEvent(QCloseEvent* event) {
  if (running_) { event->ignore(); reject(); } else QDialog::closeEvent(event);
}

int MotionBakeDialog::slider_position(double tolerance) {
  return static_cast<int>(std::lround(100 * std::log(tolerance / core::kMotionBakeMaxRelativeTolerance) /
      std::log(core::kMotionBakeMinRelativeTolerance / core::kMotionBakeMaxRelativeTolerance)));
}

void MotionBakeDialog::set_tolerance(double tolerance) {
  if (close_when_done_ || !std::isfinite(tolerance)) return;
  tolerance = std::clamp(tolerance, core::kMotionBakeMinRelativeTolerance, core::kMotionBakeMaxRelativeTolerance);
  const QSignalBlocker a(error_), b(detail_);
  error_->setValue(tolerance * 100); tolerance = error_->value() / 100;
  detail_->setValue(slider_position(tolerance));
  if (request_.relative_tolerance == tolerance) return;
  request_.relative_tolerance = tolerance; schedule();
}

void MotionBakeDialog::schedule() {
  ++generation_; apply_->setEnabled(false); prepared_.reset();
  // Retain the previous display until its replacement is ready, avoiding blank
  // frames and layout churn during scrubbing. It cannot be committed while stale.
  if (tracks_->currentIndex() >= 0) preview_track_ = tracks_->currentIndex();
  status_->setText(QStringLiteral("Updating preview… Previous curves remain visible until ready."));
  if (!request_.error.empty()) { preview_->clear(QStringLiteral("No bake preview")); status_->setText(QString::fromStdString(request_.error)); return; }
  restart_ = true;
  if (running_) worker_.request_stop();
  // Bound job launches during a drag without postponing every preview until release.
  if (!refresh_timer_.isActive()) refresh_timer_.start();
}

void MotionBakeDialog::start_work() {
  restart_ = false; completed_ = false; launched_ = generation_;
  try {
    running_ = true;
    worker_ = std::jthread([this, request = request_](std::stop_token stop) mutable {
      auto result = core::prepare_motion_bake(std::move(request), stop);
      { std::lock_guard lock(mutex_); pending_ = std::move(result); }
      completed_ = true;
    });
    timer_.start();
  } catch (const std::exception& error) {
    running_ = false; preview_->clear(QStringLiteral("Preview preparation failed")); status_->setText(QString::fromUtf8(error.what()));
  }
}

void MotionBakeDialog::poll() {
  if (!completed_) return;
  worker_.join(); running_ = false; completed_ = false; timer_.stop();
  { std::lock_guard lock(mutex_); prepared_ = std::move(pending_); pending_.reset(); }
  if (close_when_done_) { prepared_.reset(); QDialog::reject(); return; }
  if (restart_ || launched_ != generation_) {
    prepared_.reset();
    if (!refresh_timer_.isActive()) start_work();
    return;
  }
  if (!prepared_ || !prepared_->error.empty() || prepared_->cancelled || !prepared_->candidate) {
    preview_->clear(QStringLiteral("No preview — adjust detail or cancel"));
    status_->setText(prepared_ ? QString::fromStdString(prepared_->error) : QStringLiteral("Bake preparation failed")); return;
  }
  QString text; std::size_t count{}, linked{}, keys{}, total{}; double error{};
  { const QSignalBlocker block(tracks_);
    tracks_->clear();
    for (const auto& track : prepared_->tracks) {
      const auto* source = prepared_->request.source->find_container_animation_track(track.track);
      const auto name = std::string(prepared_->request.source->name_of(source->owner));
      const auto label = QString::fromStdString(name + " · " + source->property); tracks_->addItem(label);
      text += label + QStringLiteral("\nFrames %1–%2 · %3 intervals · %4 added keys\n\n")
          .arg(track.first, 0, 'g', 15).arg(track.last, 0, 'g', 15).arg(track.intervals).arg(track.added_keys);
      count += track.intervals; linked += track.linked_intervals; keys += track.added_keys; total += source->keys.size() + track.added_keys;
      error = std::max(error, track.relative_probe_error);
    }
    tracks_->setCurrentIndex(std::min(preview_track_, tracks_->count() - 1));
  }
  const double tolerance = request_.feature_aware ? request_.relative_tolerance : core::kMotionBakeRelativeTolerance;
  text += QStringLiteral("Maximum relative probe error: %1% (allowed %2%, absolute floor 0.000001).\nFinite probes do not prove exact interpolation between keys.")
      .arg(error * 100, 0, 'g', 6).arg(tolerance * 100, 0, 'g', 4);
  summary_->setPlainText(text);
  if (tracks_->currentIndex() >= 0) preview_->compare(*prepared_, static_cast<std::size_t>(tracks_->currentIndex()));
  status_->setText(QStringLiteral("Ready: %1 keys on affected tracks (%2 added); %3 intervals, %4 linked by tails.")
      .arg(total).arg(keys).arg(count).arg(linked)); apply_->setEnabled(true);
}

void show_motion_bake(core::EditorServices& editor, core::MotionBakeRequest request,
    std::function<void(const core::ActionResult&)> changed, QWidget* parent) {
  auto* dialog = new MotionBakeDialog(editor, std::move(request), std::move(changed), parent);
  dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->open();
}

}  // namespace vecto::ui::windows
