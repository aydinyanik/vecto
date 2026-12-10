#include "motion_preset_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

MotionPresetPanel::MotionPresetPanel(core::EditorServices& editor, Changed changed, std::function<void(QString)> error, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), error_(std::move(error)) {
  setObjectName(QStringLiteral("motionPresetPanel")); setAccessibleName(QStringLiteral("Motion presets"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(4, 4, 4, 4); layout->setSpacing(4);
  auto* controls = new QHBoxLayout;
  controls->addWidget(new QLabel(QStringLiteral("Key side"), this));
  auto* sides = new QWidget(this); sides->setObjectName(QStringLiteral("motionPanelSides"));
  auto* segments = new QHBoxLayout(sides); segments->setContentsMargins(0, 0, 0, 0); segments->setSpacing(0);
  incoming_ = new SegmentedCheckBox({}, SegmentedCheckBox::Edge::left, sides);
  outgoing_ = new SegmentedCheckBox({}, SegmentedCheckBox::Edge::right, sides);
  incoming_->setObjectName(QStringLiteral("motionPanelIncoming")); outgoing_->setObjectName(QStringLiteral("motionPanelOutgoing"));
  incoming_->setIconName(QStringLiteral("arrow-left-from-line")); outgoing_->setIconName(QStringLiteral("arrow-right-from-line"));
  incoming_->setAccessibleName(QStringLiteral("Incoming motion")); outgoing_->setAccessibleName(QStringLiteral("Outgoing motion"));
  incoming_->setToolTip(QStringLiteral("Incoming side. Enable both segments to edit both sides."));
  outgoing_->setToolTip(QStringLiteral("Outgoing side. Enable both segments to edit both sides."));
  incoming_->setChecked(true); segments->addWidget(incoming_); segments->addWidget(outgoing_);
  controls->addWidget(sides); controls->addStretch(); layout->addLayout(controls);
  picker_ = new MotionPresetPicker([this](core::AnimationProcedure p) {
    if (!hasSide() || pending_ || context_changed()) { request_sync(false); return; }
    const auto result = editor_.motion.set_selected_key_procedure(p, keySide());
    if (result.ok) picker_->clearSelection();
    report(result); if (result.ok && framePreview) framePreview(true);
    preview_requested_ = false; request_sync(false);
  }, this, true);
  layout->addWidget(picker_, 1);
  remove_ = new QPushButton(picker_); remove_->setObjectName(QStringLiteral("motionPanelRemove"));
  remove_->setIcon(ui_icon(u"trash", {18, 18}, QByteArrayLiteral("#D79D97"), devicePixelRatioF()));
  remove_->setIconSize({18, 18}); remove_->setFixedSize(34, 34);
  remove_->setAccessibleName(QStringLiteral("Remove motion from selected key sides"));
  remove_->setToolTip(QStringLiteral("Remove motion from selected key sides"));
  picker_->footerLayout()->addWidget(remove_);
  picker_->discardDraft = [this] { preview_requested_ = false; request_sync(false); };
  picker_->findChild<QCheckBox*>(QStringLiteral("motionLivePreview"))->setToolTip(QStringLiteral(
      "Audition selected keys. Editing elsewhere pauses preview before the edit. Apply to edit the resulting curve in the graph."));
  picker_->setAuditionCallbacks([this](std::optional<core::AnimationProcedure> p) {
    if (!hasSide() || editor_.session.transaction_active() || !picker_->selectionAvailable() || context_changed()) return false;
    const auto result = editor_.motion.begin_motion_audition(p, keySide());
    if (result.ok) lifetime_ = editor_.motion.motion_audition_lifetime();
    report(result);
    if (result.ok && framePreview) framePreview(p.has_value());
    return result.ok;
  }, [this](double seconds) {
    if (lifetime_.expired()) return false;
    if (editor_.motion.tick_motion_audition(seconds) && changed_) changed_(false);
    return editor_.motion.motion_audition_active();
  }, [this] {
    if (lifetime_.expired()) return;
    editor_.motion.end_motion_audition(); if (changed_) changed_(true);
  });
  for (auto* segment : {incoming_, outgoing_}) connect(segment, &QCheckBox::toggled, this, [this] {
    if (syncing_) return;
    picker_->pauseAudition();
    if (hasSide() && sideChanged) sideChanged(keySide());
    request_sync(true);
  });
  connect(remove_, &QPushButton::clicked, this, [this] {
    if (!hasSide() || pending_ || context_changed()) { request_sync(false); return; }
    picker_->pauseAudition();
    report(editor_.motion.set_selected_key_procedure({}, keySide())); preview_requested_ = false; request_sync(false);
  });
  qApp->installEventFilter(this);
  picker_->setSelectionAvailable(false); remove_->setEnabled(false);
}

MotionPresetPanel::~MotionPresetPanel() {
  if (qApp) qApp->removeEventFilter(this);
  picker_->detachAudition();
  if (!lifetime_.expired()) editor_.motion.end_motion_audition();
}

bool MotionPresetPanel::hasSide() const { return incoming_->isChecked() || outgoing_->isChecked(); }

core::MotionKeySide MotionPresetPanel::keySide() const {
  return incoming_->isChecked() && !outgoing_->isChecked() ? core::MotionKeySide::incoming :
      outgoing_->isChecked() && !incoming_->isChecked() ? core::MotionKeySide::outgoing : core::MotionKeySide::both;
}

void MotionPresetPanel::setKeySide(core::MotionKeySide side) {
  const bool in = side != core::MotionKeySide::outgoing, out = side != core::MotionKeySide::incoming;
  if (incoming_->isChecked() == in && outgoing_->isChecked() == out) return;
  const QSignalBlocker block_in(incoming_), block_out(outgoing_);
  incoming_->setChecked(in); outgoing_->setChecked(out);
  picker_->pauseAudition(); request_sync(true);
}

void MotionPresetPanel::refresh() {
  if (syncing_) return;
  const bool selection = selection_changed();
  if (selection || revision_ != editor_.session.document().mutation_revision()) request_sync(selection);
}

void MotionPresetPanel::showEvent(QShowEvent* event) {
  picker_->clearSelection(); QWidget::showEvent(event); request_sync(false);
}

void MotionPresetPanel::hideEvent(QHideEvent* event) {
  picker_->pauseAudition(); interaction_ = false;
  QWidget::hideEvent(event);
}

bool MotionPresetPanel::eventFilter(QObject* watched, QEvent* event) {
  if (!isVisible()) return QWidget::eventFilter(watched, event);
  auto* widget = qobject_cast<QWidget*>(watched);
  const bool outside = widget && widget != this && !isAncestorOf(widget);
  if (outside && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick ||
      event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride ||
      event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Wheel)) {
    // Pause before the destination can Auto Key or begin a key/tool transaction.
    interaction_ = event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick;
    picker_->pauseAudition();
  }
  if (outside && (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::KeyRelease)) {
    interaction_ = false; schedule_sync();
  }
  return QWidget::eventFilter(watched, event);
}

bool MotionPresetPanel::selection_changed() const {
  return session_ != editor_.session.document_session_generation() || artboard_ != editor_.session.active_artboard_id() ||
      selection_ != editor_.timeline.timeline_selection() || owners_ != editor_.session.selection().ordered;
}

bool MotionPresetPanel::context_changed() const { return selection_changed() || revision_ != editor_.session.document().mutation_revision(); }

void MotionPresetPanel::report(const core::ActionResult& result) {
  if (!result.ok) { if (error_) error_(QString::fromStdString(result.message)); }
  else if (changed_) changed_(true);
}

void MotionPresetPanel::request_sync(bool preview) {
  pending_ = true; preview_requested_ |= preview; schedule_sync();
}

void MotionPresetPanel::schedule_sync() {
  if (queued_ || !pending_ || !isVisible()) return;
  queued_ = true;
  QTimer::singleShot(0, this, [this] {
    queued_ = false;
    if (!isVisible() || interaction_ || vecto::ui::TabletInput::buttons() != Qt::NoButton || editor_.session.transaction_active()) return;
    sync();
  });
}

const std::optional<core::AnimationProcedure>& MotionPresetPanel::profile(const core::MotionKeyTarget& target) const {
  const auto* track = editor_.session.document().find_container_animation_track(target.ref.track);
  const auto key = std::ranges::find(track->keys, target.ref.key, &core::AnimationKey::id);
  return target.departure ? key->departure_procedure : key->procedure;
}

bool MotionPresetPanel::editable(const std::vector<core::MotionKeyTarget>& targets) const {
  return !targets.empty() && !editor_.session.transaction_active() && std::ranges::all_of(targets, [this](const auto& target) {
    const auto* track = editor_.session.document().find_container_animation_track(target.ref.track);
    return track && core::animation_component_editable(editor_.session.document(), {track->owner, track->property});
  });
}

void MotionPresetPanel::sync() {
  if (syncing_ || !pending_) return;
  syncing_ = true;
  const bool audition = preview_requested_;
  pending_ = preview_requested_ = false;
  // Mark the context before stop/start callbacks refresh the desktop recursively.
  session_ = editor_.session.document_session_generation(); artboard_ = editor_.session.active_artboard_id();
  revision_ = editor_.session.document().mutation_revision(); selection_ = editor_.timeline.timeline_selection(); owners_ = editor_.session.selection().ordered;
  picker_->pauseAudition();
  const bool in = !core::motion_key_targets(editor_.session.document(), selection_.keys, core::MotionKeySide::incoming, true).empty();
  const bool out = !core::motion_key_targets(editor_.session.document(), selection_.keys, core::MotionKeySide::outgoing, true).empty();
  const QSignalBlocker block_in(incoming_), block_out(outgoing_);
  incoming_->setEnabled(in); outgoing_->setEnabled(out);
  if (hasSide() && !(incoming_->isChecked() && in) && !(outgoing_->isChecked() && out) && (in || out)) {
    incoming_->setChecked(in); outgoing_->setChecked(!in && out);
  }
  const auto targets = hasSide() ? core::motion_key_targets(editor_.session.document(), selection_.keys, keySide()) : std::vector<core::MotionKeyTarget>{};
  const auto removal = hasSide() ? core::motion_key_targets(editor_.session.document(), selection_.keys, keySide(), true) : std::vector<core::MotionKeyTarget>{};
  bool first = true, mixed = false;
  std::optional<core::AnimationProcedure> common;
  for (const auto& target : targets) {
    const auto& p = profile(target);
    if (first) { common = p; first = false; } else if (common != p) mixed = true;
  }
  if (mixed) common.reset();
  picker_->setSelectionAvailable(editable(targets));
  remove_->setEnabled(editable(removal) && std::ranges::any_of(removal, [this](const auto& target) { return profile(target).has_value(); }));
  const auto side_name = !hasSide() ? QStringLiteral("No key sides") : keySide() == core::MotionKeySide::incoming ? QStringLiteral("Incoming") :
      keySide() == core::MotionKeySide::outgoing ? QStringLiteral("Outgoing") : QStringLiteral("Both");
  const auto title = side_name + (mixed ? QStringLiteral(" motion · Mixed") : QStringLiteral(" motion"));
  const auto direction = keySide() == core::MotionKeySide::outgoing ? core::MotionDirection::in : core::MotionDirection::out;
  picker_->setSelection(common, title, direction, audition);
  syncing_ = false;
  if (hasSide() && sideChanged) sideChanged(keySide());
}

}  // namespace vecto::ui::windows
