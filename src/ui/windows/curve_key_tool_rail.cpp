#include "curve_key_tool_rail.hpp"
#include "curve_key_tool_popup.hpp"
#include "ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
CurveKeyToolRail::CurveKeyToolRail(core::EditorServices& editor,
    std::function<void(const core::ActionResult&)> command, QWidget* parent) : QWidget(parent), editor_(editor) {
  setObjectName(QStringLiteral("fcurveToolRail")); setFixedWidth(34);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(3);
  using Tool = core::AnimationKeyTool;
  for (auto tool : {Tool::amplify, Tool::ease, Tool::smooth, Tool::simplify, Tool::match_loop, Tool::clamp_overshoot}) {
    auto* button = new QPushButton(this); button->setFixedSize(34, 34);
    button->setObjectName(QStringLiteral("fcurveKeyTool%1").arg(static_cast<int>(tool)));
    set_icon_button(button, curve_key_tool_icon(tool), curve_key_tool_name(tool), {19, 19});
    connect(button, &QPushButton::clicked, this, [this, tool, button, command] { show_curve_key_tool(editor_, tool, button, command); });
    layout->addWidget(button, 0, Qt::AlignLeft); buttons_.emplace_back(tool, button);
  }
  layout->addStretch(); refresh();
}
void CurveKeyToolRail::refresh() {
  const auto revision = editor_.session.document().mutation_revision();
  const auto& selection = editor_.timeline.timeline_selection().keys;
  const bool transaction = editor_.session.transaction_active();
  if (revision_ == revision && selection_ == selection && transaction_ == transaction) return;
  revision_ = revision; selection_ = selection; transaction_ = transaction;
  for (const auto& [tool, button] : buttons_) {
    if (transaction) { button->setEnabled(false); continue; }
    const auto available = core::animation_key_tool_available(editor_.session.document(), editor_.timeline.timeline_selection().keys, tool);
    button->setEnabled(available.ok && !editor_.session.transaction_active());
    button->setToolTip(curve_key_tool_name(tool) + (available.ok ? QString{} : QStringLiteral("\n") + QString::fromStdString(available.message)));
  }
}
} // namespace vecto::ui::windows
