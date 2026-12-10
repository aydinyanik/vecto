#include "rig_pose_controls.hpp"

#include "../numeric_field_factory.hpp"
#include "product_dialog.hpp"
#include "ui_icons.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
std::string weight_member(const core::Uuid& pose) { return "pose." + pose.text() + "." + std::string(core::kRigPoseWeight); }
}  // namespace

RigPoseControls::RigPoseControls(core::EditorServices& editor, ConstraintKindControls::Hooks hooks, QWidget* parent)
    : QWidget(parent), editor_(editor), hooks_(std::move(hooks)) {
  setObjectName(QStringLiteral("RigPoseControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  auto* rows = new QWidget(this);
  rows_layout_ = new QVBoxLayout(rows);
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(rows);
  empty_ = new QLabel(QStringLiteral("Pose the rig (Bones, controls, vector points, custom properties, Show Drawing), then Capture Pose. "
                                     "Each pose stores only what you changed from Neutral."), this);
  empty_->setObjectName(QStringLiteral("rig_poses.empty"));
  empty_->setWordWrap(true);
  layout->addWidget(empty_);
  auto* buttons = new QHBoxLayout;
  capture_ = new QPushButton(QStringLiteral("Capture Pose"), this);
  capture_->setObjectName(QStringLiteral("rig_poses.capture"));
  capture_->setToolTip(QStringLiteral("Store what differs from Neutral as a new pose, then return the rig to Neutral"));
  neutral_ = new QPushButton(QStringLiteral("Go to Neutral"), this);
  neutral_->setObjectName(QStringLiteral("rig_poses.go_to_neutral"));
  neutral_->setToolTip(QStringLiteral("Return the rig's own values to Neutral (keys where tracks or Auto Key are on)"));
  set_neutral_ = new QPushButton(QStringLiteral("Set Neutral"), this);
  set_neutral_->setObjectName(QStringLiteral("rig_poses.set_neutral"));
  set_neutral_->setToolTip(QStringLiteral("Make the rig's current values the Neutral every pose is relative to"));
  for (auto* button : {capture_, neutral_, set_neutral_}) buttons->addWidget(button);
  layout->addLayout(buttons);
  connect(capture_, &QPushButton::clicked, this, [this] { report(editor_.constraints.capture_pose(tag_)); });
  connect(neutral_, &QPushButton::clicked, this, [this] { report(editor_.constraints.reset_to_neutral(tag_)); });
  connect(set_neutral_, &QPushButton::clicked, this, [this] { report(editor_.constraints.set_neutral(tag_)); });
}

void RigPoseControls::rebuild(const core::ConstraintTag& tag) {
  // A row's own button may still be handling the click that changed the poses.
  while (auto* item = rows_layout_->takeAt(0)) {
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
  rows_.clear();
  auto* parent = rows_layout_->parentWidget();
  for (const auto& pose : tag.poses.poses) {
    PoseRow row{pose.id, pose.name};
    auto* line = new QWidget(parent);
    auto* box = new QHBoxLayout(line);
    box->setContentsMargins(0, 0, 0, 0);
    row.weight = ui::make_numeric_field(QString::fromStdString(pose.name), 0,
                                        {.object_name = QStringLiteral("rig_poses.weight"), .minimum = 0, .maximum = 100,
                                         .decimals = 1, .step = 1, .keyboard_tracking = false, .suffix = QStringLiteral("%")},
                                        line);
    auto* field = row.weight->editor();
    const auto member = weight_member(pose.id);
    row.key = component_key(editor_, QString::fromStdString(pose.name), [this, member] { return hooks_.addresses(member); },
                            hooks_.changed, hooks_.failed, row.weight, field);
    row.weight->setLeadingWidget(row.key);
    row.weight->setToolTip(QStringLiteral("Weight of %1; right-click › Link Property drives it from a Slider control")
                               .arg(QString::fromStdString(pose.name)));
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, member](double value) {
      if (refreshing_ || !hooks_.begin()) return;
      hooks_.edit(member, value / 100, true);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { hooks_.commit(); });
    field->setEditingCanceledCallback([this] { hooks_.cancel(); });
    box->addWidget(row.weight, 1);
    auto* more = new QToolButton(line);
    more->setObjectName(QStringLiteral("rig_poses.menu"));
    set_icon_button(more, u"ellipsis", QStringLiteral("Pose commands · Update, Apply, Mirror, Slider, Library, Rename, Delete"),
                    {18, 18});
    more->setAutoRaise(true);
    more->setAccessibleName(QStringLiteral("%1 pose commands").arg(QString::fromStdString(pose.name)));
    connect(more, &QToolButton::clicked, this, [this, id = pose.id, more] { pose_menu(id, more); });
    box->addWidget(more);
    rows_layout_->addWidget(line);
    rows_.push_back(row);
  }
}

void RigPoseControls::refresh(const core::ConstraintTag& tag) {
  refreshing_ = true;
  tag_ = tag.id;
  const bool same = rows_.size() == tag.poses.poses.size() &&
      std::ranges::equal(rows_, tag.poses.poses, [](const PoseRow& row, const core::RigPose& pose) {
        return row.pose == pose.id && row.name == pose.name;
      });
  if (!same) rebuild(tag);
  // Weights show the displayed (keyed and driven) values.
  const auto* shown = editor_.session.displayed_document().object_constraints.tag(tag.id);
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto sampled = shown ? std::ranges::find(shown->poses.poses, rows_[i].pose, &core::RigPose::id)
                               : std::vector<core::RigPose>::const_iterator{};
    const double weight = shown && sampled != shown->poses.poses.end() ? sampled->weight : tag.poses.poses[i].weight;
    set_numeric_mixed(*rows_[i].weight->editor(), false, weight * 100);
    rows_[i].key->refresh();
  }
  empty_->setVisible(rows_.empty());
  neutral_->setEnabled(!tag.poses.neutral.empty());
  refreshing_ = false;
}

void RigPoseControls::pose_menu(const core::Uuid& pose, QWidget* anchor) {
  QMenu menu(this);
  const auto index = std::size_t(std::ranges::find(rows_, pose, &PoseRow::pose) - rows_.begin());
  const auto* update = menu.addAction(QStringLiteral("Update from Rig"));
  const auto* apply = menu.addAction(QStringLiteral("Apply to Rig"));
  menu.addSeparator();
  const auto* duplicate = menu.addAction(QStringLiteral("Duplicate"));
  const auto* mirror = menu.addAction(QStringLiteral("Mirror to Other Side"));
  const auto* slider = menu.addAction(QStringLiteral("Add Slider"));
  const auto* library = save_to_library ? menu.addAction(QStringLiteral("Save to Library…")) : nullptr;
  const auto* rename = menu.addAction(QStringLiteral("Rename…"));
  auto* up = menu.addAction(QStringLiteral("Move Up"));
  auto* down = menu.addAction(QStringLiteral("Move Down"));
  up->setEnabled(index > 0);
  down->setEnabled(index + 1 < rows_.size());
  menu.addSeparator();
  const auto* remove = menu.addAction(QStringLiteral("Delete"));
  const auto* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (!chosen) return;
  if (chosen == update) report(editor_.constraints.update_pose(tag_, pose));
  else if (chosen == apply) report(editor_.constraints.apply_pose(tag_, pose));
  else if (chosen == duplicate) report(editor_.constraints.duplicate_pose(tag_, pose));
  else if (chosen == mirror) report(editor_.constraints.mirror_pose(tag_, pose));
  else if (chosen == slider) report(editor_.constraints.add_pose_slider(tag_, pose));
  else if (library && chosen == library) save_to_library(tag_, pose);
  else if (chosen == up) report(editor_.constraints.move_pose(tag_, pose, index - 1));
  else if (chosen == down) report(editor_.constraints.move_pose(tag_, pose, index + 1));
  else if (chosen == remove) report(editor_.constraints.remove_pose(tag_, pose));
  else if (chosen == rename) {
    if (const auto name = prompt_text(this, QStringLiteral("Rename Pose"), QStringLiteral("Name"),
                                      QString::fromStdString(rows_[index].name), QStringLiteral("Rename")))
      report(editor_.constraints.rename_pose(tag_, pose, name->trimmed().toStdString()));
  }
}

void RigPoseControls::report(const core::ActionResult& result) {
  if (!result.ok && hooks_.failed) hooks_.failed(QString::fromStdString(result.message));
  if (hooks_.changed) hooks_.changed();
}

}  // namespace vecto::ui::windows
