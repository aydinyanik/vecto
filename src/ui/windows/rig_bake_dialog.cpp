#include "rig_bake_dialog.hpp"
#include "window_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

namespace vecto::ui::windows {

RigBakeDialog::RigBakeDialog(core::EditorServices& editor, RigBakeKind kind, std::function<void()> changed, QWidget* parent)
  : QDialog(parent), editor_(editor), kind_(kind), changed_(std::move(changed)), selection_(editor.session.selection().ordered) {
  const bool paths = kind == RigBakeKind::paths;
  // Selected constraint tags (Object Manager rows) name what to bake.
  for (const auto& tag : editor.constraints.selected_tags()) selection_.push_back(tag);
  setObjectName(QStringLiteral("rigBakeDialog"));
  setWindowTitle(paths ? QStringLiteral("Bake Deformation to Paths") : QStringLiteral("Bake Transforms"));
  setModal(true);
  setStyleSheet(product_theme() + QStringLiteral(
      "QProgressBar{border:1px solid #484A45;border-radius:4px;background:#191A18;color:#CCCCCC;text-align:center;}"
      "QProgressBar::chunk{background:#785334;border-radius:3px;}"));
  resize(520, 330);
  auto* layout = new QVBoxLayout(this);
  auto* explanation = new QLabel(paths ? QStringLiteral(
      "Fit each path bound to Bones over the range and add an editable copy right after it, keyed with Linear "
      "path-point keys within 0.125 units. The bound artwork is hidden and keeps its binding and rig, so you can "
      "show it again at any time.") : QStringLiteral(
      "Write the constrained pose as Direct keys, reduced to Linear keys: IK Chains key every bone's rotation and "
      "stretch, other constrained objects their own position, rotation and scale. Keys in the range are replaced. "
      "The baked constraints are then disabled, so their targets no longer drive the objects; enable them again "
      "at any time."), this);
  explanation->setWordWrap(true); layout->addWidget(explanation);
  const auto& timeline = editor.timeline.active_timeline();
  first_ = range_field("rig.bake.first", "Start frame", timeline.playback_start, layout);
  last_ = range_field("rig.bake.last", "End frame", timeline.playback_end, layout);
  summary_ = new QLabel(this); summary_->setWordWrap(true); layout->addWidget(summary_);
  progress_ = new QProgressBar(this); progress_->setRange(0, 1000);
  progress_->setAccessibleName(QStringLiteral("Bake preparation progress")); layout->addWidget(progress_);
  status_ = new QLabel(this); status_->setWordWrap(true); status_->setMinimumHeight(48); layout->addWidget(status_);
  auto* buttons = new QHBoxLayout; layout->addLayout(buttons);
  run_ = new QPushButton(QStringLiteral("Prepare Bake"), this); run_->setObjectName("rig.bake.run");
  run_->setDefault(true); buttons->addWidget(run_);
  cancel_ = new QPushButton(QStringLiteral("Cancel"), this); buttons->addWidget(cancel_);
  connect(cancel_, &QPushButton::clicked, this, [this] { reject(); });
  connect(run_, &QPushButton::clicked, this, [this] { run(); });
  timer_ = new QTimer(this); timer_->setInterval(16);
  connect(timer_, &QTimer::timeout, this, [this] { poll(); });
  install_title_bar(*this, {}, true);
  if (!editor.session.transaction_active()) (void)editor.timeline.set_playing(false);
  preview();
}

void RigBakeDialog::reject() {
  if (running_) {
    close_when_done_ = true; worker_.request_stop();
    status_->setText(QStringLiteral("Cancelling; no keys have been applied."));
    cancel_->setEnabled(false); return;
  }
  QDialog::reject();
}

void RigBakeDialog::closeEvent(QCloseEvent* event) {
  if (running_) { event->ignore(); reject(); } else QDialog::closeEvent(event);
}

ui::ScrubbableDoubleSpinBox* RigBakeDialog::range_field(const char* id, const char* label, int value, QVBoxLayout* layout) {
  auto* row = ui::make_numeric_field(QString::fromUtf8(label), value, {.object_name = QString::fromUtf8(id),
      .accessible_name = QString::fromUtf8(label) + " (frame)", .minimum = -1e9, .maximum = 1e9, .decimals = 0, .step = 1, .fine = 1,
      .keyboard_tracking = false}, this);
  layout->addWidget(row);
  auto* field = row->editor(); field->setValue(value);
  connect(field, &QDoubleSpinBox::valueChanged, this, [this] { if (last_) preview(); });
  return field;
}

core::RigBakeOptions RigBakeDialog::options() const {
  return {std::int32_t(first_->value()), std::int32_t(last_->value())};
}

void RigBakeDialog::preview() {
  if (running_ || !summary_) return;
  prepared_.reset(); run_->setText(QStringLiteral("Prepare Bake"));
  const auto frames = std::max(0, int(options().last - options().first + 1));
  std::string error;
  if (kind_ == RigBakeKind::paths) {
    const auto info = core::preview_rig_path_bake(editor_.session.document(), selection_, options());
    roots_ = info.bindings; error = info.error;
    summary_->setText(QStringLiteral("%1 path(s) from %2 binding(s), %3 frames").arg(info.paths).arg(info.bindings.size()).arg(frames));
  } else {
    const auto info = core::preview_rig_bake(editor_.session.document(), selection_, options());
    roots_ = info.tags; error = info.error;
    summary_->setText(QStringLiteral("%1 constraint(s), %2 frames").arg(info.tags.size()).arg(frames));
  }
  status_->setText(editor_.session.transaction_active() ? QStringLiteral("Finish the active edit before baking.")
                                                : QString::fromStdString(error));
  run_->setEnabled(error.empty() && !editor_.session.transaction_active());
}

void RigBakeDialog::run() {
  if (prepared_) {
    const auto result = kind_ == RigBakeKind::paths ? editor_.drawing_layers.commit_rig_path_bake(std::move(*prepared_))
                                                     : editor_.drawing_layers.commit_rig_bake(std::move(*prepared_));
    prepared_.reset();
    if (result.ok) { changed_(); accept(); }
    else { preview(); status_->setText(QString::fromStdString(result.message)); }
    return;
  }
  if (running_ || editor_.session.transaction_active()) return;
  (void)editor_.timeline.set_playing(false);
  const auto source = std::make_shared<const core::Document>(editor_.session.document());
  const auto settings = options();
  running_ = true; completed_ = false; percent_ = 0;
  first_->setEnabled(false); last_->setEnabled(false); run_->setEnabled(false);
  status_->setText(kind_ == RigBakeKind::paths ? QStringLiteral("Fitting the bound paths…") : QStringLiteral("Sampling the solved pose…"));
  timer_->start();
  worker_ = std::jthread([this, source, settings, roots = roots_, paths = kind_ == RigBakeKind::paths](std::stop_token stop) {
    const auto report = [this](auto done, auto total) { percent_ = int(done * 1000 / std::max<std::size_t>(total, 1)); };
    auto result = paths ? core::prepare_rig_path_bake(source, roots, settings, stop, report)
                        : core::prepare_rig_bake(source, roots, settings, stop, report);
    { std::lock_guard lock(mutex_); pending_ = std::move(result); }
    completed_ = true;
  });
}

void RigBakeDialog::poll() {
  progress_->setValue(percent_);
  if (!completed_) return;
  worker_.join(); running_ = false; timer_->stop();
  progress_->setValue(1000);
  { std::lock_guard lock(mutex_); prepared_ = std::move(pending_); pending_.reset(); }
  if (close_when_done_) { prepared_.reset(); QDialog::reject(); return; }
  first_->setEnabled(true); last_->setEnabled(true);
  if (!prepared_ || !prepared_->candidate || !prepared_->error.empty() || prepared_->cancelled) {
    const auto error = prepared_ ? prepared_->error : std::string("Bake failed");
    preview(); status_->setText(QString::fromStdString(error)); return;
  }
  status_->setText((kind_ == RigBakeKind::paths ? QStringLiteral("Ready: %1 path-point keys from %2 probed frames. Apply creates one undo step.")
                                                  : QStringLiteral("Ready: %1 Linear keys from %2 sampled frames. Apply creates one undo step."))
      .arg(prepared_->keys).arg(prepared_->samples));
  run_->setText(QStringLiteral("Apply Bake")); run_->setEnabled(true);
}

void show_rig_bake(core::EditorServices& editor, RigBakeKind kind, std::function<void()> changed, QWidget* parent) {
  auto* dialog = new RigBakeDialog(editor, kind, std::move(changed), parent);
  dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->open();
}
}  // namespace vecto::ui::windows
