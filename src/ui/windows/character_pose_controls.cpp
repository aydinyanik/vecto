#include "character_pose_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <unordered_set>

namespace vecto::ui::windows {
namespace {

QPushButton* pose_button(const QString& label, const QString& help, QWidget* parent) {
  auto* button = new QPushButton(label, parent);
  button->setObjectName(help);
  bind_attribute_help(button, help);
  return button;
}

}  // namespace

CharacterPoseControls::CharacterPoseControls(core::EditorServices& editor,
                                             std::function<void(const core::ActionResult&)> report, QWidget* parent)
    : QWidget(parent), editor_(editor), report_(std::move(report)) {
  setObjectName(QStringLiteral("characterPoseControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Retarget Pose"), this));
  state_ = new QLabel(this);
  state_->setObjectName(QStringLiteral("character.pose.state"));
  state_->setWordWrap(true);
  state_->setForegroundRole(QPalette::PlaceholderText);
  layout->addWidget(state_);
  // One row: store the pose on the canvas or the rest pose, or put the rig back into the stored pose.
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(6);
  capture_ = pose_button(QStringLiteral("Set from Current Pose"), QStringLiteral("character.pose.capture"), this);
  clear_ = pose_button(QStringLiteral("Use Rest Pose"), QStringLiteral("character.pose.clear"), this);
  apply_ = pose_button(QStringLiteral("Reset Rig"), QStringLiteral("character.pose.apply"), this);
  buttons->addWidget(capture_);
  buttons->addWidget(clear_);
  buttons->addWidget(apply_);
  layout->addLayout(buttons);
  connect(capture_, &QPushButton::clicked, this, [this] {
    report_(editor_.drawing_layers.capture_retarget_pose(owner_));
  });
  connect(clear_, &QPushButton::clicked, this, [this] {
    report_(editor_.drawing_layers.clear_retarget_pose(owner_));
  });
  connect(apply_, &QPushButton::clicked, this, [this] {
    report_(editor_.drawing_layers.apply_retarget_pose(owner_));
  });
}

void CharacterPoseControls::refresh(const core::CharacterDefinition& definition, bool pending) {
  owner_ = definition.owner;
  const auto& pose = definition.retarget_pose;
  std::unordered_set<core::Uuid> parts;
  for (const auto& value : pose) parts.insert(value.part);
  if (pose.empty()) state_->setText(QStringLiteral("Stored: the rest pose."));
  else if (parts.size() == 1) state_->setText(QStringLiteral("Stored: a set pose, 1 part away from rest."));
  else state_->setText(QStringLiteral("Stored: a set pose, %1 parts away from rest.").arg(parts.size()));
  capture_->setEnabled(!pending);
  clear_->setEnabled(!pending && !pose.empty());
  apply_->setEnabled(!pending);
}

}  // namespace vecto::ui::windows
