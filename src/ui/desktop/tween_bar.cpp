#include "tween_bar.hpp"

#include "../numeric_field.hpp"
#include "../windows/mixed_value_widgets.hpp"
#include "../system_cursor.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"

#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <cmath>

namespace vecto_desktop {

namespace core = vecto::core;
using vecto::ui::ScrubbableDoubleSpinBox;
using vecto::ui::system_cursor;
using vecto::ui::windows::attribute_tooltip;
using vecto::ui::windows::bind_attribute_help;
using vecto::ui::windows::set_icon_button;

namespace {
void help(QWidget* widget, const QString& id) {
  widget->setToolTip(attribute_tooltip(id));
  bind_attribute_help(widget, id);
}

ScrubbableDoubleSpinBox* ease_field(QWidget* parent, const QString& label, const QString& name, const QString& id) {
  auto* field = new ScrubbableDoubleSpinBox(parent);
  field->setObjectName(name);
  field->setFieldLabel(label);
  field->setAccessibleName(label);
  field->setRange(0.0, 100.0);
  field->setDecimals(1);
  field->setSingleStep(1.0);
  field->setScrubStep(1.0);
  field->setSuffix(QStringLiteral("%"));
  field->setDefaultValue(0.0);
  field->setKeyboardTracking(false);
  field->setFixedWidth(124);
  help(field, id);
  return field;
}
}  // namespace

TweenBar::TweenBar(DesktopShell& shell, QWidget* parent)
    : QScrollArea(parent), shell_(shell),
      gesture_(shell.editor(), [this](QString message) { shell_.show_warning(message); },
               [this](const core::ActionResult& result) { done(result); }) {
  setObjectName(QStringLiteral("TweenContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  gesture_.set_artboard_scope(true);
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setFixedHeight(48);
  auto* content = new QWidget;
  auto* row = new QHBoxLayout(content);
  row->setSizeConstraint(QLayout::SetMinimumSize);
  setWidget(content);
  row->setContentsMargins(8, 2, 4, 2);
  row->setSpacing(7);
  auto* title = new QLabel(QStringLiteral("Tween"), this);
  help(title, QStringLiteral("timeline.tween.bar"));
  row->addWidget(title);
  state_ = new QLabel(this);
  state_->setObjectName(QStringLiteral("TweenState"));
  help(state_, QStringLiteral("timeline.tween.state"));
  row->addWidget(state_);
  ease_out_ = ease_field(this, QStringLiteral("Ease Out"), QStringLiteral("TweenEaseOut"), QStringLiteral("timeline.tween.ease_out"));
  ease_in_ = ease_field(this, QStringLiteral("Ease In"), QStringLiteral("TweenEaseIn"), QStringLiteral("timeline.tween.ease_in"));
  for (auto* field : {ease_in_, ease_out_}) {
    row->addWidget(field);
    const bool in = field == ease_in_;
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, in](double percent) {
      if (syncing_ || !gesture_.begin(in ? "Tween Ease In" : "Tween Ease Out")) return;
      const auto ease = percent / 100.0;
      if (gesture_.check(shell_.editor().drawing_layers.set_drawing_tweens(spans(), in ? std::nullopt : std::optional{ease},
                                                                           in ? std::optional{ease} : std::nullopt, std::nullopt)))
        shell_.canvas().submit_scene();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
    field->setStepFinishedCallback([this] { if (gesture_) gesture_.commit(); });
    field->setEditingCanceledCallback([this] { if (gesture_) gesture_.cancel(); });
  }
  step_ = new QComboBox(this);
  step_->setObjectName(QStringLiteral("TweenStep"));
  step_->setAccessibleName(QStringLiteral("Tween step"));
  step_->addItem(QStringLiteral("Ones"), 1);
  step_->addItem(QStringLiteral("Twos"), 2);
  step_->addItem(QStringLiteral("Threes"), 3);
  help(step_, QStringLiteral("timeline.tween.step"));
  connect(step_, &QComboBox::activated, this, [this](int index) {
    done(shell_.editor().drawing_layers.set_drawing_tweens(spans(), std::nullopt, std::nullopt, step_->itemData(index).toInt()));
  });
  row->addWidget(step_);
  match_lines_ = new QToolButton(this);
  match_lines_->setObjectName(QStringLiteral("TweenMatchLines"));
  match_lines_->setAutoRaise(true);
  match_lines_->setCheckable(true);
  match_lines_->setFixedSize(28, 28);
  set_icon_button(match_lines_, u"waypoints", attribute_tooltip(QStringLiteral("timeline.tween.match_lines")), {18, 18});
  match_lines_->setAccessibleName(QStringLiteral("Match Lines"));
  bind_attribute_help(match_lines_, QStringLiteral("timeline.tween.match_lines"));
  connect(match_lines_, &QToolButton::toggled, this, [this](bool shown) {
    if (syncing_) return;
    shell_.editor().drawing_layers.set_tween_match_lines(shown);
    shell_.canvas().submit_scene_and_overlays(false);
  });
  row->addWidget(match_lines_);
  row->addStretch();
  hide();
}

std::vector<core::DrawingExposureRef> TweenBar::spans() const {
  auto& editor = shell_.editor();
  std::vector<core::DrawingExposureRef> result;
  const auto& document = editor.session.document();
  for (const auto& ref : editor.timeline.timeline_selection().exposures) {
    const auto sheet = core::drawing_sheet_for_edit(document, ref.layer);
    const auto index = sheet ? core::drawing_exposure_at(*sheet, ref.start) : std::nullopt;
    if (index && sheet->exposures[*index].start == ref.start && sheet->exposures[*index].tween &&
        std::ranges::find(result, ref) == result.end())
      result.push_back(ref);
  }
  return result;
}

void TweenBar::done(const core::ActionResult& result) {
  if (!result.ok && !result.message.empty()) shell_.show_warning(QString::fromStdString(result.message));
  shell_.canvas().submit_scene();
  shell_.sync_panels({});
}

void TweenBar::sync() {
  auto& editor = shell_.editor();
  const auto selected = spans();
  setVisible(!selected.empty());
  if (selected.empty() || gesture_) return;
  const auto& document = editor.session.document();
  std::vector<core::DrawingTween> values;
  for (const auto& ref : selected) {
    const auto& sheet = *document.find_group(ref.layer)->drawing_sheet;
    values.push_back(core::resolved_drawing_tween(document, *sheet.exposures[*core::drawing_exposure_at(sheet, ref.start)].tween));
  }
  const auto& first = values.front();
  const bool linked = std::ranges::any_of(values, [](const auto& v) { return !v.easing_source.text().empty(); });
  const QSignalBlocker block_out(ease_out_), block_in(ease_in_), block_step(step_), block_lines(match_lines_);
  syncing_ = true;
  state_->setText(QStringLiteral("%1 selected%2").arg(selected.size()).arg(linked ? QStringLiteral(" · Linked easing") : QString{}));
  using vecto::ui::windows::set_numeric_mixed;
  set_numeric_mixed(*ease_in_, std::ranges::any_of(values, [&](const auto& v) { return v.ease_in != first.ease_in; }), first.ease_in * 100);
  set_numeric_mixed(*ease_out_, std::ranges::any_of(values, [&](const auto& v) { return v.ease_out != first.ease_out; }), first.ease_out * 100);
  vecto::ui::windows::set_combo_mixed(*step_, std::ranges::any_of(values, [&](const auto& v) { return v.step != first.step; }), first.step - 1);
  ease_in_->setEnabled(!linked); ease_out_->setEnabled(!linked);
  match_lines_->setChecked(editor.drawing_layers.tween_match_lines());

  syncing_ = false;
}

}  // namespace vecto_desktop
