#include "pivot_quick_control.hpp"
#include "attribute_help.hpp"
#include "menu_button.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/alignment_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

PivotQuickControl::PivotQuickControl(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview_changed, std::function<void(QString)> failed,
    QWidget* parent)
  : QFrame(parent), editor_(editor), changed_(std::move(changed)),
      preview_changed_(std::move(preview_changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("PivotControl"));
  setToolTip(QStringLiteral("Set each object's pivot without moving its artwork"));
  button_ = new QToolButton(this);
  button_->setObjectName(QStringLiteral("PivotButton"));
  vecto::ui::windows::bind_attribute_help(button_, QStringLiteral("PivotButton"), {}, QStringLiteral("Pivot"));
  button_->setText(QStringLiteral("Pivot"));
  button_->setAccessibleName(QStringLiteral("Set selection pivot"));
  arrow_ = new QToolButton(this);
  arrow_->setObjectName(QStringLiteral("PivotMenuButton"));
  vecto::ui::windows::bind_attribute_help(arrow_, QStringLiteral("PivotMenuButton"), {}, QStringLiteral("Pivot"));
  arrow_->setAccessibleName(QStringLiteral("Open pivot locations"));
  arrow_->setIcon(ui_icon(u"chevron-down", {14, 14}, QByteArrayLiteral("#D9DBD4"), devicePixelRatioF()));
  arrow_->setIconSize({14, 14});
  fit_split_dropdown(*this, *button_, *arrow_);
  menu_ = new QMenu(this);
  menu_->setObjectName(QStringLiteral("PivotMenu"));
  menu_->setAccessibleName(QStringLiteral("Pivot locations"));
  auto* action = new QWidgetAction(menu_);
  auto* panel = new QWidget(menu_);
  panel->setObjectName(QStringLiteral("PivotPanel"));
  panel->setMinimumWidth(348);
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(10);
  auto* title = new QLabel(QStringLiteral("PIVOT POSITION"), panel);
  title->setObjectName(QStringLiteral("PivotSectionLabel"));
  layout->addWidget(title);
  auto* grid = new QGridLayout;
  grid->setSpacing(6);
  using Anchor = core::GeneratedMemberAnchor;
  static constexpr std::array<Anchor, 9> locations{
      Anchor::top_left, Anchor::top_center, Anchor::top_right,
      Anchor::left, Anchor::center, Anchor::right,
      Anchor::bottom_left, Anchor::bottom_center, Anchor::bottom_right};
  static constexpr std::array<QStringView, 9> labels{
      u"Top Left", u"Top", u"Top Right", u"Left", u"Center", u"Right",
      u"Bottom Left", u"Bottom", u"Bottom Right"};
  for (std::size_t index = 0; index < locations.size(); ++index) {
    auto* choice = make_choice(labels[index].toString(), locations[index], panel);
    grid->addWidget(choice, static_cast<int>(index / 3), static_cast<int>(index % 3));
  }
  layout->addLayout(grid);
  auto* separator = new QFrame(panel);
  separator->setObjectName(QStringLiteral("PivotSeparator"));
  separator->setFixedHeight(1);
  layout->addWidget(separator);
  baseline_ = make_choice(QStringLiteral("Baseline"), Anchor::baseline, panel);
  baseline_->setObjectName(QStringLiteral("PivotBaseline"));
  baseline_->setToolTip(QStringLiteral("Center of the first text baseline · text objects only"));
  layout->addWidget(baseline_);
  action->setDefaultWidget(panel);
  menu_->addAction(action);
  connect(button_, &QToolButton::clicked, this, [this] { open_menu(); });
  connect(arrow_, &QToolButton::clicked, this, [this] { open_menu(); });
  connect(menu_, &QMenu::aboutToShow, this, [this] { refresh(); set_menu_active(true); });
  connect(menu_, &QMenu::aboutToHide, this, [this] {
    cancel_preview();
    set_menu_active(false);
  });
  refresh();
}

void PivotQuickControl::refresh() {
  setEnabled(editor_.alignment.can_set_selection_pivot(core::GeneratedMemberAnchor::center));
  baseline_->setEnabled(editor_.alignment.can_set_selection_pivot(core::GeneratedMemberAnchor::baseline));
}

QPushButton* PivotQuickControl::make_choice(const QString& label, core::GeneratedMemberAnchor location, QWidget* parent) {
  auto* choice = new AlignmentPreviewButton(label, parent);
  choice->setObjectName(QStringLiteral("PivotLocation"));
  choice->setProperty("pivotChoice", true);
  choice->setMinimumSize(100, 38);
  choice->setCursor(system_cursor(Qt::PointingHandCursor));
  choice->setToolTip(QStringLiteral("Preview %1 pivot without moving the object; click to apply").arg(label));
  choice->setPreviewCallbacks(
      [this, choice, location] { preview(choice, location); },
      [this, choice] { if (preview_choice_ == choice) cancel_preview(); });
  connect(choice, &QPushButton::clicked, this, [this, location] {
    menu_->hide();
    run_field_menu_command(this, this, [this, location] {
      const auto result = editor_.alignment.set_selection_pivot(location);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
      refresh();
    });
  });
  return choice;
}

void PivotQuickControl::preview(AlignmentPreviewButton* choice, core::GeneratedMemberAnchor location) {
  if (!menu_->isVisible() || preview_choice_ == choice) return;
  cancel_preview();
  const auto started = editor_.session.begin_transaction("Set Pivot");
  if (!started.ok) return;
  const auto result = editor_.alignment.stream_selection_pivot(location);
  if (!result.ok) {
    (void)editor_.session.cancel_transaction();
    failed_(QString::fromStdString(result.message));
  } else {
    preview_choice_ = choice;
  }
  preview_changed_();
}

void PivotQuickControl::cancel_preview() {
  if (!preview_choice_) return;
  preview_choice_ = nullptr;
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  preview_changed_();
}

void PivotQuickControl::open_menu() {
  run_field_menu_command(this, this, [this] {
    refresh();
    if (!isEnabled()) return;
    menu_->ensurePolished();
    menu_->popup(right_aligned_popup_position(*this, menu_->sizeHint()));
  });
}

void PivotQuickControl::set_menu_active(bool active) {
  setProperty("menuOpen", active);
  style()->unpolish(this); style()->polish(this); update();
  button_->setDown(active); arrow_->setDown(active);
  if (!active) { button_->clearFocus(); arrow_->clearFocus(); }
}

}  // namespace vecto::ui::windows
