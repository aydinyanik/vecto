#include "timeline_key_selection_bar.hpp"
#include "curve_key_tool_popup.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtGui/QPainter>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include <algorithm>
#include <cmath>
#include <set>

namespace vecto::ui::windows {
namespace {
std::set<double> selected_times(const core::EditorServices& editor) {
  std::set<double> result;
  for (const auto& ref : editor.timeline.timeline_selection().keys) {
    const auto* track = editor.session.document().find_container_animation_track(ref.track);
    if (!track) continue;
    const auto key = std::ranges::find(track->keys, ref.key, &core::AnimationKey::id);
    if (key != track->keys.end()) result.insert(key->frame);
  }
  return result;
}
} // namespace
TimelineKeySelectionBar::TimelineKeySelectionBar(core::EditorServices& editor,
    std::function<void(const core::ActionResult&)> command, QWidget* parent)
    : QWidget(parent), editor_(editor), command_(std::move(command)) {
  setObjectName(QStringLiteral("timelineKeySelectionBar"));
  auto* row = new QHBoxLayout(this); row->setContentsMargins(2, 2, 2, 2); row->setSpacing(1);
  const std::array icons{u"trash-2", u"square-centerline-dashed-horizontal", u"grip-vertical", u"copy-plus",
      u"arrow-right-from-line", curve_key_tool_icon(core::AnimationKeyTool::simplify), curve_key_tool_icon(core::AnimationKeyTool::match_loop)};
  const std::array names{"Delete", "Reverse", "EvenlySpace", "DuplicateToPlayhead", "MoveToPlayhead", "Simplify", "MatchLoop"};
  const std::array tips{"Delete selected keys", "Reverse selected keys", "Evenly space key times, keeping the first and last fixed",
      "Duplicate selection to playhead", "Move selection to playhead", "Simplify Keys", "Match Loop Ends"};
  for (std::size_t i = 0; i < buttons_.size(); ++i) {
    auto* button = buttons_[i] = new QToolButton(this);
    button->setObjectName(QStringLiteral("timelineKeySelection") + QString::fromLatin1(names[i]));
    button->setAutoRaise(true); button->setFixedSize(25, 25);
    set_icon_button(button, icons[i], QString::fromLatin1(tips[i]), {18, 18});
    connect(button, &QToolButton::clicked, this, [this, i, button] { invoke(static_cast<int>(i), button); });
    row->addWidget(button);
  }
  adjustSize(); hide();
}
bool TimelineKeySelectionBar::editing() const { return invoking_ || (popup_ && popup_->isVisible()); }
void TimelineKeySelectionBar::place(double center) {
  const auto times = selected_times(editor_);
  if (times.empty()) { hide(); return; }
  const bool available = !editor_.session.transaction_active();
  for (auto* button : buttons_) button->setEnabled(available);
  buttons_[1]->setEnabled(available && times.size() > 1);
  buttons_[2]->setEnabled(available && times.size() > 2);
  for (std::size_t i : {std::size_t{5}, std::size_t{6}}) {
    if (!available) continue;
    const auto tool = i == 5 ? core::AnimationKeyTool::simplify : core::AnimationKeyTool::match_loop;
    const auto state = core::animation_key_tool_available(editor_.session.document(), editor_.timeline.timeline_selection().keys, tool);
    buttons_[i]->setEnabled(available && state.ok);
    buttons_[i]->setToolTip(curve_key_tool_name(tool) + QStringLiteral("\n") + (state.ok
        ? QStringLiteral("Applies to eligible selected tracks; other keys remain unchanged.")
        : QString::fromStdString(state.message)));
  }
  move(std::clamp(static_cast<int>(std::lround(center - width() / 2.0)), 0, std::max(0, parentWidget()->width() - width())), 1);
  show(); raise();
}
void TimelineKeySelectionBar::invoke(int index, QWidget* anchor) {
  const QScopedValueRollback<bool> invoking(invoking_, true);
  if (index >= 5) {
    popup_ = show_curve_key_tool(editor_, index == 5 ? core::AnimationKeyTool::simplify : core::AnimationKeyTool::match_loop, anchor, command_);
    return;
  }
  if (index == 0) { command_(editor_.timeline.delete_selected_keys()); return; }
  if (index == 1) { command_(editor_.timeline.mirror_selected_keys()); return; }
  if (index == 2) { command_(editor_.timeline.evenly_space_selected_keys()); return; }
  const auto times = selected_times(editor_);
  if (times.empty()) return;
  auto result = editor_.timeline.begin_key_transaction(index == 3 ? "Duplicate Keys to Playhead" : "Move Keys to Playhead");
  if (result.ok) {
    result = editor_.timeline.stream_selected_key_transform(editor_.timeline.current_frame() - *times.begin(), 0, index == 3);
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  command_(result);
}
void TimelineKeySelectionBar::paintEvent(QPaintEvent*) {
  QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(neutral_theme_color(QColor(QStringLiteral("#3d4045"))));
  painter.setBrush(neutral_theme_color(QColor(QStringLiteral("#15191C"))));
  painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5),
                          ui_corner_radius(4, this), ui_corner_radius(4, this));
}
} // namespace vecto::ui::windows
