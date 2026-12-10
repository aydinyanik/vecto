#include "physics_bake_dialog.hpp"
#include "window_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/physics_commands.hpp"

namespace vecto::ui::windows {

PhysicsBakeDialog::PhysicsBakeDialog(core::EditorServices& editor, std::function<void()> changed, QWidget* parent)
  : QDialog(parent), editor_(editor), changed_(std::move(changed)), selection_(editor.session.selection().ordered) {
  setObjectName(QStringLiteral("physicsBakeDialog"));
  setWindowTitle(QStringLiteral("Bake Physics to Transform Keys"));
  setModal(true); setStyleSheet(product_theme()+QStringLiteral(
      "QProgressBar{border:1px solid #484A45;border-radius:4px;background:#191A18;color:#CCCCCC;text-align:center;}"
      "QProgressBar::chunk{background:#785334;border-radius:3px;}"
      "QCheckBox::indicator{width:14px;height:14px;border:1px solid #656565;border-radius:3px;background:#191A18;}"
      "QCheckBox::indicator:checked{background:#A86E3C;border-color:#D48643;}"));
  resize(570,510);
  auto* layout=new QVBoxLayout(this);
  auto* explanation=new QLabel(QStringLiteral(
      "Create one Linear key per frame for Position X, Position Y and Rotation. "
      "Original animation and physics settings are preserved, including after save/reopen. "
      "Unbake restores live simulation; Re-bake updates motion from your current settings. "
      "Re-bake replaces manual edits to baked keys. Outside-range keys are retained."),this);
  explanation->setWordWrap(true); layout->addWidget(explanation);
  const auto& timeline=editor.timeline.active_timeline();
  first_=range_field("physics.bake.first","Start frame",timeline.playback_start,layout);
  last_=range_field("physics.bake.last","End frame",timeline.playback_end,layout);
  replace_=new MixedStateCheckBox(QStringLiteral("Replace keys in range and enable conflicting tracks"),this);
  replace_->setObjectName("physics.bake.replace"); replace_->setAccessibleName(replace_->text());
  layout->addWidget(replace_);
  summary_=new QPlainTextEdit(this); summary_->setReadOnly(true);
  summary_->setAccessibleName(QStringLiteral("Bake selection and track conflict preview")); layout->addWidget(summary_);
  progress_=new QProgressBar(this); progress_->setRange(0,1000);
  progress_->setAccessibleName(QStringLiteral("Bake preparation progress")); layout->addWidget(progress_);
  status_=new QLabel(this); status_->setWordWrap(true); status_->setAccessibleName("Bake status");
  status_->setMinimumHeight(76); status_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Minimum);
  layout->addWidget(status_);
  auto* buttons=new QHBoxLayout; layout->addLayout(buttons);
  run_=new QPushButton(QStringLiteral("Prepare Bake"),this); run_->setObjectName("physics.bake.run");
  run_->setAccessibleName(QStringLiteral("Prepare Bake")); run_->setDefault(true); buttons->addWidget(run_);
  cancel_=new QPushButton(QStringLiteral("Cancel"),this); cancel_->setAccessibleName("Cancel bake"); buttons->addWidget(cancel_);
  connect(cancel_,&QPushButton::clicked,this,[this]{reject();});
  connect(run_,&QPushButton::clicked,this,[this]{run();});
  connect(replace_,&QCheckBox::clicked,this,[this]{preview();});
  timer_=new QTimer(this); timer_->setInterval(16);
  connect(timer_,&QTimer::timeout,this,[this]{poll();});
  install_title_bar(*this,{},true);
  if (!editor.session.transaction_active()) (void)editor.timeline.set_playing(false);
  preview();
}

void PhysicsBakeDialog::reject() {
  if (running_) {
    close_when_done_=true; worker_.request_stop();
    status_->setText(QStringLiteral("Cancelling; no keys have been applied."));
    cancel_->setEnabled(false); return;
  }
  QDialog::reject();
}

void PhysicsBakeDialog::closeEvent(QCloseEvent* event) {
  if (running_) { event->ignore(); reject(); } else QDialog::closeEvent(event);
}

ui::ScrubbableDoubleSpinBox* PhysicsBakeDialog::range_field(const char* id,const char* label,int value,QVBoxLayout* layout) {
  auto* row=ui::make_numeric_field(QString::fromUtf8(label),value,{.object_name=QString::fromUtf8(id),
      .accessible_name=QString::fromUtf8(label)+" (frame)",.minimum=-1e9,.maximum=1e9,.decimals=0,.step=1,.fine=1,
      .keyboard_tracking=false},this); layout->addWidget(row);
  auto* field=row->editor(); field->setValue(value);
  auto committed=std::make_shared<double>(value);
  field->setEditingCanceledCallback([field,committed] { field->setValue(*committed); });
  connect(field,&QDoubleSpinBox::editingFinished,this,[field,committed] { *committed=field->value(); });
  // Range options own a transient scrub snapshot, with no document history.
  connect(field,&QDoubleSpinBox::valueChanged,this,[this]{if(last_) preview();});
  return field;
}

core::PhysicsBakeOptions PhysicsBakeDialog::options() const {
  return {std::int32_t(first_->value()),std::int32_t(last_->value()),replace_->isChecked()};
}

void PhysicsBakeDialog::preview() {
  if (running_ || !summary_) return;
  prepared_.reset(); run_->setText("Prepare Bake"); run_->setAccessibleName("Prepare Bake");
  const auto info=core::preview_physics_bake(editor_.session.document(),selection_,options());
  QString text=QStringLiteral("%1 eligible / %2 selected\n%3 Linear keys in %4 tracks\n%5 existing keys replaced; %6 disabled tracks enabled.")
      .arg(info.owners.size()).arg(info.selected).arg(info.keys).arg(info.owners.size()*3)
      .arg(info.replaced_keys).arg(info.disabled_tracks);
  for (const auto& conflict:info.conflicts) text+='\n'+QString::fromStdString(conflict);
  summary_->setPlainText(text);
  const bool conflict=!info.conflicts.empty() && !replace_->isChecked();
  status_->setText(editor_.session.transaction_active() ? QStringLiteral("Finish the active edit before baking.") :
      !info.error.empty() ? QString::fromStdString(info.error) : conflict ?
      QStringLiteral("Choose Replace keys in range to proceed with these conflicts.") :
      QStringLiteral("Bake / Re-bake uses preserved source animation. Per-frame sampling approximates motion between keys."));
  run_->setEnabled(info.error.empty() && !conflict && !editor_.session.transaction_active());
}

void PhysicsBakeDialog::run() {
  if (prepared_) {
    const auto result=editor_.physics.commit_physics_bake(std::move(*prepared_)); prepared_.reset();
    if (result.ok) { changed_(); accept(); }
    else { preview(); status_->setText(QString::fromStdString(result.message)); }
    return;
  }
  if (running_ || editor_.session.transaction_active()) return;
  (void)editor_.timeline.set_playing(false);
  const auto source=std::make_shared<const core::Document>(editor_.session.document());
  const auto settings=options();
  running_=true; completed_=false; percent_=0;
  first_->setEnabled(false); last_->setEnabled(false); replace_->setEnabled(false); run_->setEnabled(false);
  status_->setText("Preparing simulation and transform keys…"); timer_->start();
  worker_=std::jthread([this,source,settings](std::stop_token stop) {
    auto result=core::prepare_physics_bake(source,selection_,settings,stop,[this](auto done,auto total) {
      percent_=int(done*990/total);
    });
    { std::lock_guard lock(mutex_); pending_=std::move(result); }
    completed_=true;
  });
}

void PhysicsBakeDialog::poll() {
  progress_->setValue(percent_);
  if (!completed_) return;
  worker_.join(); running_=false; timer_->stop();
  progress_->setValue(1000);
  { std::lock_guard lock(mutex_); prepared_=std::move(pending_); pending_.reset(); }
  if (close_when_done_) { prepared_.reset(); QDialog::reject(); return; }
  first_->setEnabled(true); last_->setEnabled(true); replace_->setEnabled(true);
  if (!prepared_ || !prepared_->candidate || !prepared_->error.empty() || prepared_->cancelled) {
    const auto error=prepared_ ? prepared_->error : "Bake failed";
    preview(); status_->setText(QString::fromStdString(error)); return;
  }
  const auto& m=prepared_->metrics;
  status_->setText(QStringLiteral("Ready. Maximum sampled error: %1 units / %2°. "
      "Midpoint error: %3 units / %4°. Linear keys approximate motion between frames. Apply creates one undo entry.")
      .arg(m.sampled_position_error,0,'g',5).arg(m.sampled_angle_error,0,'g',5)
      .arg(m.midpoint_position_error,0,'g',5).arg(m.midpoint_angle_error,0,'g',5));
  run_->setText("Apply Bake"); run_->setAccessibleName("Apply Bake"); run_->setEnabled(true);
}

void show_physics_bake(core::EditorServices& editor,std::function<void()> changed,QWidget* parent) {
  auto* dialog=new PhysicsBakeDialog(editor,std::move(changed),parent);
  dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->open();
}

}  // namespace vecto::ui::windows
