#include "fcurve_editor.hpp"
#include "curve_key_tool_rail.hpp"
#include "attribute_help.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"

#include <utility>

namespace vecto::ui::windows {

FCurveEditor::FCurveEditor(core::EditorServices& editor, FCurveCanvas::Command command, QWidget* parent)
  : QWidget(parent), editor_(editor), command_(std::move(command)) {
  setObjectName(QStringLiteral("fcurveEditor"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(2);
  auto* controls = new QScrollArea(this);
  controls->setObjectName(QStringLiteral("fcurveKeyControls"));
  controls->setWidgetResizable(true);
  controls->setFrameShape(QFrame::NoFrame);
  controls->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  controls->setFixedHeight(52);
  auto* toolbar = new QWidget(controls);
  auto* row = new QHBoxLayout(toolbar);
  row->setContentsMargins(4, 2, 4, 2); row->setSpacing(4);
  const auto add_divider = [toolbar, row] {
    auto* divider = new QFrame(toolbar);
    divider->setObjectName(QStringLiteral("fcurveToolbarDivider"));
    divider->setFixedSize(2, 28);
    row->addWidget(divider);
  };
  controls->setWidget(toolbar);
  layout->addWidget(controls);
  interpolation_ = new QComboBox(this);
  interpolation_->setObjectName(QStringLiteral("fcurveInterpolation"));
  interpolation_->setAccessibleName(QStringLiteral("Selected key interpolation"));
  interpolation_->addItems({QStringLiteral("Spline"), QStringLiteral("Linear"), QStringLiteral("Step")});
  interpolation_->setFixedWidth(interpolation_->fontMetrics().horizontalAdvance(QStringLiteral("Spline")) + 34);
  row->addWidget(interpolation_);
  mode_ = new QComboBox(this);
  mode_->setObjectName(QStringLiteral("fcurveTangentMode"));
  mode_->setAccessibleName(QStringLiteral("Selected key tangent mode"));
  mode_->addItems({QStringLiteral("Automatic"), QStringLiteral("Linked"), QStringLiteral("Broken")});
  mode_->setFixedWidth(mode_->fontMetrics().horizontalAdvance(QStringLiteral("Automatic")) + 34);
  row->addWidget(mode_);
  add_divider();
  const QStringList names{QStringLiteral("Frame"), QStringLiteral("Value"),
                           QStringLiteral("In slope"), QStringLiteral("Out slope")};
  const QStringList objects{QStringLiteral("fcurveKeyFrame"), QStringLiteral("fcurveKeyValue"),
                             QStringLiteral("fcurveIncomingSlope"), QStringLiteral("fcurveOutgoingSlope")};
  for (int i = 0; i < 4; ++i) {
    auto* field = new ui::ScrubbableDoubleSpinBox(this);
    fields_[i] = field;
    field->setObjectName(objects[i]); field->setAccessibleName(names[i]);
    field->setFieldLabel(names[i]); field->setRange(-1.0e9, 1.0e9);
    field->setDefaultValue(0); field->setDecimals(i == 0 ? 6 : 4);
    field->setSingleStep(i == 0 ? 1 : 0.1); field->setScrubStep(i == 0 ? 1 : 0.1);
    field->setScrubModifierSteps(0.01, i == 0 ? 10 : 1);
    if (i == 0) {
      field->setScrubSnapsToStep(true);
      field->setToolTip(QStringLiteral("Drag in whole frames. Alt-drag for fine subframe timing; Shift-drag for 10-frame steps."));
      field->setAccessibleDescription(field->toolTip());
    }
    const int label_width = field->fontMetrics().horizontalAdvance(names[i]);
    const int value_width = field->fontMetrics().horizontalAdvance(
        i == 0 ? QStringLiteral("-9999.999999") : QStringLiteral("-999.99"));
    field->setFixedWidth(std::max(100, label_width + value_width + 28));
    row->addWidget(field);
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [this, i](double value) { edit_field(i, value); });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this, i] {
      if (editing_field_ != i) return;
      editing_field_ = -1;
      command_(editor_.session.commit_transaction());
    });
    field->setEditingCanceledCallback([this] {
      if (editing_field_ < 0) return;
      editing_field_ = -1;
      command_(editor_.session.cancel_transaction());
    });
  }
  add_divider();
  const QStringView tangent_icons[]{u"unlink", u"link", u"tangent-symmetrize"};
  const QStringList tangent_labels{QStringLiteral("Break handles"), QStringLiteral("Link handles"),
                                  QStringLiteral("Symmetrize handles")};
  const QStringList tangent_ids{QStringLiteral("break_handles"), QStringLiteral("link_handles"),
                               QStringLiteral("symmetrize_handles")};
  for (int i = 0; i < 3; ++i) {
    auto* button = new QPushButton(this);
    tangent_actions_[i] = button;
    button->setObjectName(QStringLiteral("fcurveTangentAction%1").arg(i));
    set_icon_button(button, tangent_icons[i], tangent_labels[i]);
    button->setFixedSize(34, 34);
    button->setEnabled(false);
    bind_attribute_help(button, QStringLiteral("timeline.fcurve.") + tangent_ids[i]);
    connect(button, &QPushButton::clicked, this, [this, i] {
      tangent_command(i == 0 ? core::AnimationTangentMode::broken : core::AnimationTangentMode::unified,
                      {}, {}, i == 2);
    });
    row->addWidget(button);
  }
  add_divider();
  zero_length_ = new QPushButton(this);
  zero_length_->setObjectName(QStringLiteral("fcurveZeroLength"));
  zero_length_->setAccessibleName(QStringLiteral("Zero tangent length"));
  set_icon_button(zero_length_, u"tangent-zero-length", QStringLiteral("Zero tangent length (L)"));
  zero_length_->setFixedSize(34, 34);
  bind_attribute_help(zero_length_, QStringLiteral("timeline.fcurve.zero_length"));
  row->addWidget(zero_length_);
  zero_angle_ = new QPushButton(this);
  zero_angle_->setObjectName(QStringLiteral("fcurveZeroAngle"));
  zero_angle_->setAccessibleName(QStringLiteral("Zero tangent angle"));
  set_icon_button(zero_angle_, u"tangent-zero-angle", QStringLiteral("Zero tangent angle (0)"));
  zero_angle_->setFixedSize(34, 34);
  bind_attribute_help(zero_angle_, QStringLiteral("timeline.fcurve.zero_angle"));
  row->addWidget(zero_angle_);
  row->addStretch();
  motion_side_ = new QComboBox(this);
  motion_side_->setObjectName(QStringLiteral("fcurveMotionSide"));
  motion_side_->setAccessibleName(QStringLiteral("Motion key side"));
  motion_side_->addItems({QStringLiteral("Incoming"), QStringLiteral("Outgoing"), QStringLiteral("Both")});
  motion_side_->setToolTip(QStringLiteral("Incoming: previous key → selected key. Outgoing: selected key → next key. Both targets both neighboring intervals; it is separate from the preset's ease shape."));
  motion_side_->setMinimumWidth(motion_side_->fontMetrics().horizontalAdvance(QStringLiteral("Incoming")) + 38);
  bind_attribute_help(motion_side_, QStringLiteral("timeline.fcurve.motion_side"));
  presets_ = new QPushButton(this);
  presets_->setObjectName(QStringLiteral("fcurveMotionPresets"));
  presets_->setAccessibleName(QStringLiteral("Visual motion presets"));
  set_icon_button(presets_, u"activity", QStringLiteral("Motion"));
  presets_->setFixedSize(34, 34);
  presets_->setCheckable(true);
  bind_attribute_help(presets_, QStringLiteral("timeline.fcurve.motion"));
  connect(presets_, &QPushButton::clicked, this, [this] {
    refresh_motion_controls();
    if (openMotionPanel) { if (picker_) picker_->pauseAudition(); openMotionPanel(motion_side()); return; }
    ensure_picker();
    const auto direction = motion_side() == core::MotionKeySide::incoming ? core::MotionDirection::out
        : motion_side() == core::MotionKeySide::outgoing ? core::MotionDirection::in : core::MotionDirection::in_out;
    picker_->setSelection(common_motion(), motion_side_->currentText() + QStringLiteral(" motion"), direction);
    const auto bounds = screen()->availableGeometry();
    picker_->resize(594, std::min(560, std::max(180, bounds.height() - 20)));
    auto point = presets_->mapToGlobal(QPoint(0, -picker_->height()));
    point.setX(std::clamp(point.x(), bounds.left(), std::max(bounds.left(), bounds.right() - picker_->width())));
    point.setY(std::clamp(point.y(), bounds.top(), std::max(bounds.top(), bounds.bottom() - picker_->height())));
    picker_->move(point); picker_->show();
  });
  row->addWidget(presets_);
  remove_motion_ = new QPushButton(this);
  remove_motion_->setObjectName(QStringLiteral("fcurveRemoveMotion"));
  remove_motion_->setProperty("destructiveIcon", true);
  set_icon_button(remove_motion_, u"activity-remove", QStringLiteral("Remove motion"));
  remove_motion_->setFixedSize(34, 34);
  remove_motion_->setEnabled(false);
  bind_attribute_help(remove_motion_, QStringLiteral("timeline.fcurve.remove_motion"));
  connect(remove_motion_, &QPushButton::clicked, this, [this] {
    command_(editor_.motion.set_selected_key_procedure(std::nullopt, motion_side()));
  });
  row->addWidget(remove_motion_);
  bake_motion_ = new QPushButton(this);
  bake_motion_->setObjectName(QStringLiteral("fcurveBakeMotionButton"));
  set_icon_button(bake_motion_, u"activity-bake", QStringLiteral("Bake motion to editable keys"));
  bake_motion_->setFixedSize(34, 34);
  bake_motion_->setEnabled(false);
  bind_attribute_help(bake_motion_, QStringLiteral("timeline.fcurve.bake_motion"));
  connect(bake_motion_, &QPushButton::clicked, this, [this] {
    const auto intervals = core::motion_key_side_targets(editor_.session.document(),
        editor_.timeline.timeline_selection().keys, motion_side());
    show_motion_bake(editor_, editor_.motion.make_motion_bake_request(intervals, true),
        [this](const core::ActionResult& result) {
          command_(result);
          if (result.ok) { refresh(true); canvas_->frameAll(); }
        }, this);
  });
  row->addWidget(bake_motion_);
  row->addWidget(motion_side_);
  connect(motion_side_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    refresh_motion_controls(); if (motionSideChanged) motionSideChanged(motion_side());
  });
  auto* selected = new QPushButton(this);
  frame_selected_ = selected;
  selected->setObjectName(QStringLiteral("fcurveFrameSelected"));
  set_icon_button(selected, u"focus", QStringLiteral("Frame Selected (S)"), QSize(18, 18));
  selected->setFixedSize(34, 34);
  bind_attribute_help(selected, QStringLiteral("timeline.fcurve.frame_selected"));
  auto* fit = new QPushButton(this);
  fit->setObjectName(QStringLiteral("fcurveFrameAll"));
  set_icon_button(fit, u"scan", QStringLiteral("Frame All (H)"), QSize(18, 18));
  fit->setFixedSize(34, 34);
  bind_attribute_help(fit, QStringLiteral("timeline.fcurve.frame_all"));
  auto* speed = new QPushButton(this);
  speed->setObjectName(QStringLiteral("fcurveSpeedToggle"));
  speed->setAccessibleName(QStringLiteral("Show speed graph"));
  set_icon_button(speed, u"gauge", QStringLiteral("Show speed graph"), QSize(19, 19));
  bind_attribute_help(speed, QStringLiteral("timeline.fcurve.speed"));
  speed->setCheckable(true);
  speed->setFixedSize(34, 34);
  canvas_ = new FCurveCanvas(editor_, command_, this);
  auto* graph = new QHBoxLayout;
  graph->setContentsMargins(0, 0, 0, 0); graph->setSpacing(4);
  tool_rail_ = new CurveKeyToolRail(editor_, command_, this);
  tool_rail_->layout()->addWidget(speed);
  tool_rail_->layout()->addWidget(selected);
  tool_rail_->layout()->addWidget(fit);
  graph->addWidget(tool_rail_); graph->addWidget(canvas_, 1); layout->addLayout(graph, 1);
  connect(zero_length_, &QPushButton::clicked, canvas_, &FCurveCanvas::zeroTangentLength);
  connect(zero_angle_, &QPushButton::clicked, canvas_, &FCurveCanvas::zeroTangentAngle);
  connect(speed, &QPushButton::toggled, canvas_, &FCurveCanvas::setSpeedVisible);
  connect(selected, &QPushButton::clicked, canvas_, &FCurveCanvas::frameSelection);
  connect(fit, &QPushButton::clicked, canvas_, &FCurveCanvas::frameAll);
  connect(interpolation_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (!refreshing_ && index >= 0) command_(editor_.timeline.set_selected_key_interpolation(
        index == 0 ? core::AnimationInterpolation::spline : index == 1
            ? core::AnimationInterpolation::linear : core::AnimationInterpolation::step));
  });
  connect(mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (!refreshing_ && index >= 0) tangent_command(static_cast<core::AnimationTangentMode>(index));
  });
  // Start unavailable until the first selection refresh, including empty editors.
  for (auto* button : {zero_length_, zero_angle_, presets_, remove_motion_, bake_motion_, frame_selected_})
    button->setEnabled(false);
  interpolation_->setEnabled(false); mode_->setEnabled(false); motion_side_->setEnabled(false);
  for (auto* field : fields_) field->setEnabled(false);
}

// The popup gallery is built on first open; the desktop uses the docked Motion panel.
void FCurveEditor::ensure_picker() {
  if (picker_) return;
  picker_ = new MotionPresetPicker([this](core::AnimationProcedure procedure) {
    const auto result = editor_.motion.set_selected_key_procedure(procedure, motion_side());
    command_(result);
    if (result.ok) { canvas_->refresh(true); canvas_->frameSelection(); }
  }, this);
  picker_->setAuditionCallbacks([this](std::optional<core::AnimationProcedure> p) {
    const auto result = editor_.motion.begin_motion_audition(p, motion_side());
    if (result.ok) {
      audition_lifetime_ = editor_.motion.motion_audition_lifetime();
      canvas_->refresh(true);
      if (p) canvas_->frameSelection(); else canvas_->frameAll();
    }
    command_(result); return result.ok;
  }, [this](double seconds) {
    if (audition_lifetime_.expired()) return false;
    if (editor_.motion.tick_motion_audition(seconds)) {
      if (auditionFrameChanged) auditionFrameChanged(); else command_({true, {}});
    }
    return editor_.motion.motion_audition_active();
  }, [this] {
    if (audition_lifetime_.expired()) return;
    editor_.motion.end_motion_audition(); command_({true, {}});
    canvas_->refresh(true);
  });
}

FCurveEditor::~FCurveEditor() {
  if (picker_) picker_->detachAudition();
  // Editor may already have been destroyed by its owning desktop window.
  if (!audition_lifetime_.expired()) editor_.motion.end_motion_audition();
}

void FCurveEditor::setMotionKeySide(core::MotionKeySide side) {
  const QSignalBlocker blocker(motion_side_);
  motion_side_->setCurrentIndex(side == core::MotionKeySide::incoming ? 0 : side == core::MotionKeySide::outgoing ? 1 : 2);
  refresh_motion_controls();
}

void FCurveEditor::refresh(bool model_changed) {
  // History closes the document transaction without a field editingFinished.
  if (editing_field_ >= 0 && !editor_.session.transaction_active()) editing_field_ = -1;
  if (isHidden()) {
    refresh_pending_ = true;
    pending_model_change_ = pending_model_change_ || model_changed;
    return;
  }
  model_changed = model_changed || std::exchange(pending_model_change_, false);
  refresh_pending_ = false;
  const bool active = editor_.motion.motion_audition_active();
  const auto revision = editor_.motion.animation_display_document().mutation_revision();
  const bool display_changed = active != audition_display_active_ || revision != audition_display_revision_;
  audition_display_active_ = active; audition_display_revision_ = revision;
  canvas_->refresh(model_changed || display_changed);
  const bool transaction_changed = last_transaction_ != editor_.session.transaction_active();
  last_transaction_ = editor_.session.transaction_active();
  tool_rail_->refresh();
  const auto& selection = editor_.timeline.timeline_selection().keys;
  const bool selection_changed = last_key_selection_ != selection;
  last_key_selection_ = selection;
  if (editing_field_ >= 0 || (!model_changed && !transaction_changed && !selection_changed)) return;
  refreshing_ = true;
  std::vector<const core::AnimationKey*> keys;
  std::vector<std::pair<double, double>> slopes;
  bool numeric = true;
  for (const auto& ref : editor_.timeline.timeline_selection().keys) {
    const auto* track = editor_.session.document().find_container_animation_track(ref.track);
    if (!track) continue;
    const auto key = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
    if (key == track->keys.end()) continue;
    keys.push_back(&*key);
    numeric = numeric && track->value_type == core::AnimationValueType::number;
    const auto i = static_cast<std::size_t>(key - track->keys.begin());
    slopes.emplace_back(core::animation_key_slope(*track, i, true),
                        core::animation_key_slope(*track, i, false));
  }
  frame_selected_->setEnabled(!keys.empty() || !editor_.timeline.timeline_selection().tracks.empty());
  const bool editable = !keys.empty() && !editor_.session.transaction_active();
  refresh_motion_controls();
  interpolation_->setEnabled(editable); mode_->setEnabled(editable && numeric);
  zero_length_->setEnabled(editable && numeric); zero_angle_->setEnabled(editable && numeric);
  for (auto* button : tangent_actions_) button->setEnabled(editable && numeric);
  for (int i = 0; i < 4; ++i) fields_[i]->setEnabled(editable && (i == 0 || numeric));
  if (!keys.empty()) {
    const auto value = [&](std::size_t k, int i) {
      if (i == 0) return static_cast<double>(keys[k]->frame);
      if (i == 1) return numeric ? std::get<double>(keys[k]->value) : 0.0;
      return i == 2 ? slopes[k].first : slopes[k].second;
    };
    for (int i = 0; i < 4; ++i) {
      bool mixed{};
      for (std::size_t k = 1; k < keys.size(); ++k) mixed = mixed || value(k, i) != value(0, i);
      set_numeric_mixed(*fields_[i], mixed, mixed ? std::nullopt : std::optional{value(0, i)});
    }
    const auto same_interpolation = std::ranges::all_of(keys, [&](const auto* key) {
      return key->interpolation == keys.front()->interpolation;
    });
    interpolation_->setCurrentIndex(same_interpolation ?
        (keys.front()->interpolation == core::AnimationInterpolation::spline ? 0 :
         keys.front()->interpolation == core::AnimationInterpolation::linear ? 1 : 2) : -1);
    const auto same_mode = std::ranges::all_of(keys, [&](const auto* key) {
      return key->tangents.mode == keys.front()->tangents.mode;
    });
    mode_->setCurrentIndex(same_mode ? static_cast<int>(keys.front()->tangents.mode) : -1);
  }
  refreshing_ = false;
}

FCurveCanvas* FCurveEditor::canvas() const noexcept { return canvas_; }

void FCurveEditor::hideEvent(QHideEvent* event) {
  if (editing_field_ >= 0) {
    editing_field_ = -1;
    command_(editor_.session.cancel_transaction());
  }
  if (picker_) picker_->hide();
  QWidget::hideEvent(event);
}

void FCurveEditor::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  if (refresh_pending_) refresh(false);
}

void FCurveEditor::tangent_command(core::AnimationTangentMode mode, std::optional<double> in,
                      std::optional<double> out, bool symmetrize) {
  auto result = editor_.timeline.begin_key_transaction("Set Tangents");
  if (result.ok) {
    result = editor_.timeline.stream_selected_key_tangents(mode, in, out, {}, {}, {}, {}, symmetrize);
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  command_(result);
}

void FCurveEditor::edit_field(int field, double value) {
  if (refreshing_) return;
  if (editing_field_ < 0) {
    const auto& selection = editor_.timeline.timeline_selection();
    if (selection.keys.empty()) return;
    const auto ref = selection.primary_key.value_or(selection.keys.front());
    const auto* track = editor_.session.document().find_container_animation_track(ref.track);
    if (!track) return;
    const auto key = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
    if (key == track->keys.end()) return;
    baseline_frame_ = key->frame;
    baseline_mode_ = key->tangents.mode;
    const auto result = editor_.timeline.begin_key_transaction("Edit Key Properties");
    if (!result.ok) { command_(result); return; }
    editing_field_ = field;
  }
  if (editing_field_ != field) return;
  core::ActionResult result;
  if (field == 0) result = editor_.timeline.stream_selected_key_transform(
      value - baseline_frame_, 0);
  else if (field == 1) result = editor_.timeline.stream_selected_key_value(value);
  else result = editor_.timeline.stream_selected_key_tangents(
      baseline_mode_ == core::AnimationTangentMode::broken ? baseline_mode_ : core::AnimationTangentMode::unified,
      field == 2 ? std::optional{value} : std::nullopt,
      field == 3 ? std::optional{value} : std::nullopt);
  command_(result);
}

core::MotionKeySide FCurveEditor::motion_side() const {
  return motion_side_->currentIndex() == 0 ? core::MotionKeySide::incoming
      : motion_side_->currentIndex() == 1 ? core::MotionKeySide::outgoing : core::MotionKeySide::both;
}

std::optional<core::AnimationProcedure> FCurveEditor::common_motion() const {
  const auto targets = core::motion_key_targets(editor_.session.document(), editor_.timeline.timeline_selection().keys, motion_side());
  std::optional<core::AnimationProcedure> common;
  for (const auto& target : targets) {
    const auto* track = editor_.session.document().find_container_animation_track(target.ref.track);
    if (!track) return {};
    const auto key = std::ranges::find(track->keys, target.ref.key, &core::AnimationKey::id);
    if (key == track->keys.end()) return {};
    const auto& profile = target.departure ? key->departure_procedure : key->procedure;
    if (!profile || (common && common != profile)) return {};
    common = profile;
  }
  return common;
}

void FCurveEditor::refresh_motion_controls() {
  const auto& selection = editor_.timeline.timeline_selection().keys;
  const auto& document = editor_.session.document();
  bool available[3]{};
  const core::MotionKeySide sides[]{core::MotionKeySide::incoming, core::MotionKeySide::outgoing, core::MotionKeySide::both};
  auto* model = qobject_cast<QStandardItemModel*>(motion_side_->model());
  for (int i = 0; i < 3; ++i) {
    available[i] = !core::motion_key_side_targets(document, selection, sides[i], true).empty();
    if (model && model->item(i)) model->item(i)->setEnabled(available[i]);
  }
  const bool editable = !editor_.session.transaction_active();
  motion_side_->setEnabled(editable && available[2]);
  {
    QSignalBlocker block(motion_side_);
    if (available[2] && (motion_side_->currentIndex() < 0 || !available[motion_side_->currentIndex()]))
      motion_side_->setCurrentIndex(available[0] ? 0 : 1);
  }
  const auto targets = core::motion_key_side_targets(document, selection, motion_side());
  const auto removable = core::motion_key_targets(document, selection, motion_side(), true);
  const bool has_motion = std::ranges::any_of(removable, [&](const auto& target) {
    const auto* track = document.find_container_animation_track(target.ref.track);
    const auto key = std::ranges::find(track->keys, target.ref.key, &core::AnimationKey::id);
    return key != track->keys.end() && (target.departure ? key->departure_procedure : key->procedure).has_value();
  });
  presets_->setEnabled(editable && !targets.empty());
  remove_motion_->setEnabled(editable && has_motion);
  bake_motion_->setEnabled(editable && has_motion && !targets.empty());
  presets_->setChecked(has_motion);
}

}  // namespace vecto::ui::windows
