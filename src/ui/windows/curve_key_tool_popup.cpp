#include "curve_key_tool_popup.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
class CurveKeyToolPopup final : public QDialog {
 public:
  CurveKeyToolPopup(core::EditorServices& editor, core::AnimationKeyTool tool, QWidget* anchor,
      std::function<void(const core::ActionResult&)> command)
      : QDialog(anchor->window(), Qt::Popup), editor_(editor), tool_(tool), command_(std::move(command)) {
    setObjectName(QStringLiteral("curveKeyToolPopup"));
    setWindowTitle(curve_key_tool_name(tool));
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 8, 10, 8); layout->setSpacing(6);
    auto* title = new QLabel(windowTitle(), this);
    auto font = title->font(); font.setBold(true); title->setFont(font); layout->addWidget(title);
    auto* amount = new ui::ScrubbableDoubleSpinBox(this);
    amount->setObjectName(QStringLiteral("curveKeyToolAmount"));
    const bool simplify = tool == core::AnimationKeyTool::simplify;
    const bool smooth = tool == core::AnimationKeyTool::smooth;
    amount->setFieldLabel(simplify ? QStringLiteral("Max error") : smooth ? QStringLiteral("Strength") : QStringLiteral("Amount"));
    amount->setAccessibleName(amount->fieldLabel());
    amount->setRange(0, simplify ? 1e9 : smooth ? 100 : 400);
    amount->setDecimals(simplify ? 6 : 2);
    amount->setSingleStep(simplify ? .01 : 1); amount->setScrubStep(simplify ? .01 : 1);
    amount->setScrubModifierSteps(simplify ? .001 : .1, simplify ? .1 : 10);
    if (!simplify) amount->setSuffix(QStringLiteral("%"));
    const double initial = simplify ? .1 : smooth ? 50 : 100;
    amount->setDefaultValue(initial); amount->setValue(initial);
    options_.amount = simplify ? initial : initial / 100;
    amount->setToolTip(simplify ? QStringLiteral("Maximum curve deviation in property units. Endpoints and unselected keys are retained.")
        : smooth ? QStringLiteral("Reduce jitter between consecutive selected keys while keeping each section's endpoint values fixed.")
        : tool == core::AnimationKeyTool::ease ? QStringLiteral("Scale tangent reach without changing its direction.")
        : QStringLiteral("Scale the selected motion's distance from the chosen baseline."));
    layout->addWidget(amount);
    connect(amount, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, simplify](double value) {
      options_.amount = simplify ? value : value / 100; preview();
    });
    amount->setEditingCanceledCallback([this] { reject(); });
    if (tool == core::AnimationKeyTool::amplify) {
      auto* baseline = new QComboBox(this);
      baseline->setObjectName(QStringLiteral("curveKeyToolBaseline"));
      baseline->setAccessibleName(QStringLiteral("Amplitude baseline"));
      baseline->addItems({QStringLiteral("Endpoint line"), QStringLiteral("Selected mean"), QStringLiteral("Zero"), QStringLiteral("Custom value")});
      layout->addWidget(baseline);
      auto* value = new ui::ScrubbableDoubleSpinBox(this);
      value->setObjectName(QStringLiteral("curveKeyToolBaselineValue"));
      value->setFieldLabel(QStringLiteral("Baseline")); value->setAccessibleName(QStringLiteral("Custom baseline"));
      value->setRange(-1e9, 1e9); value->setDecimals(4); value->setDefaultValue(0);
      value->setSingleStep(.1); value->setScrubStep(.1); value->setEnabled(false);
      layout->addWidget(value);
      connect(baseline, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, value](int index) {
        options_.baseline = static_cast<core::AnimationKeyBaseline>(index);
        value->setEnabled(options_.baseline == core::AnimationKeyBaseline::custom); preview();
      });
      connect(value, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v) { options_.baseline_value = v; preview(); });
      value->setEditingCanceledCallback([this] { reject(); });
    }
    if (tool == core::AnimationKeyTool::ease) {
      auto* side = new QComboBox(this);
      side->setObjectName(QStringLiteral("curveKeyToolSide")); side->setAccessibleName(QStringLiteral("Tangent sides"));
      side->addItems({QStringLiteral("Both sides"), QStringLiteral("Incoming"), QStringLiteral("Outgoing")});
      layout->addWidget(side);
      connect(side, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        options_.side = static_cast<core::AnimationEaseSide>(index); preview();
      });
    }
    status_ = new QLabel(this); status_->setObjectName(QStringLiteral("curveKeyToolStatus"));
    status_->setWordWrap(true); layout->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this);
    apply_ = buttons->button(QDialogButtonBox::Apply); apply_->setDefault(true);
    connect(apply_, &QPushButton::clicked, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject); layout->addWidget(buttons);
    setMinimumWidth(250);
    const auto result = editor_.timeline.begin_key_transaction(windowTitle().toStdString());
    transaction_ = result.ok;
    if (!result.ok) { status_->setText(QString::fromStdString(result.message)); apply_->setEnabled(false); }
    else preview();
    adjustSize();
    QPoint point = anchor->mapToGlobal(QPoint(anchor->width(), 0));
    const auto* screen = QGuiApplication::screenAt(point);
    if (screen) {
      const auto area = screen->availableGeometry();
      point.setX(std::clamp(point.x(), area.left(), std::max(area.left(), area.right() - width() + 1)));
      point.setY(std::clamp(point.y(), area.top(), std::max(area.top(), area.bottom() - height() + 1)));
    }
    move(point);
  }
  void accept() override {
    if (!transaction_ || !apply_->isEnabled()) return;
    transaction_ = false; command_(editor_.session.commit_transaction()); QDialog::accept();
  }
  void reject() override { cancel(); QDialog::reject(); }
 protected:
  void hideEvent(QHideEvent* event) override { cancel(); QDialog::hideEvent(event); deleteLater(); }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.fillRect(rect(), neutral_theme_color(QColor(QStringLiteral("#202428"))));
    p.setPen(neutral_theme_color(QColor(QStringLiteral("#51565d")))); p.drawRect(rect().adjusted(0, 0, -1, -1));
  }
 private:
  void cancel() {
    if (!transaction_) return;
    transaction_ = false; command_(editor_.session.cancel_transaction());
  }
  void preview() {
    if (!transaction_) return;
    const auto result = editor_.timeline.stream_selected_key_tool(tool_, options_);
    apply_->setEnabled(result.ok);
    status_->setText(result.ok ? QStringLiteral("%1 keys selected · live preview")
        .arg(editor_.timeline.timeline_selection().keys.size()) : QString::fromStdString(result.message));
    command_(result);
  }
  core::EditorServices& editor_;
  core::AnimationKeyTool tool_;
  std::function<void(const core::ActionResult&)> command_;
  core::AnimationKeyToolOptions options_;
  QLabel* status_{};
  QPushButton* apply_{};
  bool transaction_{};
};
} // namespace

QString curve_key_tool_name(core::AnimationKeyTool tool) {
  switch (tool) {
    case core::AnimationKeyTool::amplify: return QStringLiteral("Amplify / Attenuate");
    case core::AnimationKeyTool::ease: return QStringLiteral("Ease Strength");
    case core::AnimationKeyTool::smooth: return QStringLiteral("Smooth");
    case core::AnimationKeyTool::simplify: return QStringLiteral("Simplify Keys");
    case core::AnimationKeyTool::match_loop: return QStringLiteral("Match Loop Ends");
    case core::AnimationKeyTool::clamp_overshoot: return QStringLiteral("Clamp Overshoot");
  }
  return {};
}
const char16_t* curve_key_tool_icon(core::AnimationKeyTool tool) {
  switch (tool) {
    case core::AnimationKeyTool::amplify: return u"move-vertical";
    case core::AnimationKeyTool::ease: return u"spline";
    case core::AnimationKeyTool::smooth: return u"waves";
    case core::AnimationKeyTool::simplify: return u"spline-pointer";
    case core::AnimationKeyTool::match_loop: return u"repeat";
    case core::AnimationKeyTool::clamp_overshoot: return u"fold-vertical";
  }
  return u"spline";
}
QDialog* show_curve_key_tool(core::EditorServices& editor, core::AnimationKeyTool tool, QWidget* anchor,
    std::function<void(const core::ActionResult&)> command) {
  if (editor.session.transaction_active()) { command({false, "Finish the active gesture first"}); return nullptr; }
  const auto available = core::animation_key_tool_available(editor.session.document(), editor.timeline.timeline_selection().keys, tool);
  if (!available.ok) { command(available); return nullptr; }
  if (tool == core::AnimationKeyTool::match_loop || tool == core::AnimationKeyTool::clamp_overshoot) {
    auto result = editor.timeline.begin_key_transaction(curve_key_tool_name(tool).toStdString());
    if (result.ok) {
      result = editor.timeline.stream_selected_key_tool(tool, {});
      if (result.ok) result = editor.session.commit_transaction();
      else (void)editor.session.cancel_transaction();
    }
    command(result); return nullptr;
  }
  auto* popup = new CurveKeyToolPopup(editor, tool, anchor, std::move(command));
  popup->show();
  return popup;
}
} // namespace vecto::ui::windows
