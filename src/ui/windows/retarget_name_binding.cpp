#include "retarget_name_binding.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rig_poses.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QStringList>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <string>
#include <string_view>

namespace vecto::ui::windows {
namespace {

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

QString id_text(const core::Uuid& id) { return QString::fromStdString(id.text()); }

// A row's object, with its parent so same-named parts on both sides can be told apart.
QString object_label(const core::Document& document, const core::Uuid& id) {
  auto label = text_of(document.name_of(id));
  if (label.isEmpty()) label = QStringLiteral("Unnamed object");
  if (const auto parent = document.parent_of(id); parent && document.object_of(*parent))
    label += QStringLiteral("  (in %1)").arg(text_of(document.name_of(*parent)));
  return label;
}

QString status_text(core::AnimationClipSlotStatus status) {
  switch (status) {
    case core::AnimationClipSlotStatus::matched: return QStringLiteral("Matched by name");
    case core::AnimationClipSlotStatus::chosen: return QStringLiteral("Picked");
    case core::AnimationClipSlotStatus::missing: return QStringLiteral("⚠ No object of this name");
    case core::AnimationClipSlotStatus::ambiguous: return QStringLiteral("⚠ Several objects have this name");
    case core::AnimationClipSlotStatus::shared: return QStringLiteral("⚠ Also picked for another part");
    case core::AnimationClipSlotStatus::deleted: return QStringLiteral("⚠ Made from an object that is gone");
  }
  return {};
}

}  // namespace

RetargetNameBinding::RetargetNameBinding(core::EditorServices& editor, std::function<void()> picked,
                                         QWidget* parent)
    : QWidget(parent), editor_(editor), picked_(std::move(picked)) {
  setObjectName(QStringLiteral("retargetNameBinding"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  same_ = new QLabel(this);
  same_->setWordWrap(true);
  same_->setProperty("retargetNote", true);
  layout->addWidget(same_);
  title_ = new AttributeGroupTitle(QStringLiteral("Parts by Name"), this);
  layout->addWidget(title_);
  table_ = new QWidget(this);
  grid_ = new QGridLayout(table_);
  grid_->setContentsMargins(0, 0, 0, 0);
  grid_->setColumnStretch(2, 1);
  layout->addWidget(table_);

  root_row_ = new QWidget(this);
  auto* root_layout = new QVBoxLayout(root_row_);
  root_layout->setContentsMargins(0, 0, 0, 0);
  root_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Root"), root_row_));
  auto* form = new QFormLayout;
  root_motion_ = new QComboBox(root_row_);
  root_motion_->setObjectName(QStringLiteral("animation.retarget.name.root_motion"));
  root_motion_->setAccessibleName(QStringLiteral("Root Motion"));
  bind_attribute_help(root_motion_, QStringLiteral("animation.retarget.name.root_motion"));
  root_motion_->addItem(QStringLiteral("In Place"), QStringLiteral("in_place"));
  root_motion_->addItem(QStringLiteral("Relative"), QStringLiteral("relative"));
  root_motion_->addItem(QStringLiteral("Absolute"), QStringLiteral("absolute"));
  form->addRow(QStringLiteral("Root Motion"), root_motion_);
  root_layout->addLayout(form);
  layout->addWidget(root_row_);

  issues_ = new QLabel(this);
  issues_->setObjectName(QStringLiteral("animation.retarget.name.issues"));
  issues_->setWordWrap(true);
  layout->addWidget(issues_);
  layout->addStretch();
}

std::optional<core::RootMotion> RetargetNameBinding::root_motion() const {
  if (root_row_->isHidden()) return std::nullopt;
  return core::parse_root_motion(root_motion_->currentData().toString().toStdString());
}

void RetargetNameBinding::show_binding(const core::Uuid& clip, const core::Uuid& target) {
  const bool same_pair = clip == clip_ && target == target_;
  if (!same_pair) chosen_.clear();
  clip_ = clip;
  target_ = target;
  const auto& document = editor_.session.document();
  plan_ = core::animation_clip_binding_plan(document, clip, target, chosen_);
  if (!same_pair) {
    // Another character starts from where it stands; the clip's own character lands where it was made.
    const QSignalBlocker blocker(root_motion_);
    root_motion_->setCurrentIndex(plan_.same_character ? 2 : 1);
  }
  // The old rows go once control returns to the event loop: a row's own pick may rebuild them.
  while (auto* item = grid_->takeAt(0)) {
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
  rows_.clear();
  const auto target_name = text_of(document.name_of(target));
  same_->setText(plan_.same_character
                     ? QStringLiteral("This clip was made on %1; every part plays on itself.").arg(target_name)
                     : QString{});
  same_->setHidden(!plan_.same_character);
  table_->setHidden(plan_.same_character);
  title_->setHidden(plan_.same_character);
  if (!plan_.same_character) {
    const auto scope = core::rig_pose_scope(document, target);
    // Same-named objects under one parent are numbered in hierarchy order, so each can be picked.
    QStringList labels;
    for (const auto& id : scope) labels << object_label(document, id);
    for (qsizetype index = 0; index < labels.size(); ++index) {
      if (labels.count(labels[index]) < 2) continue;
      const auto label = labels[index];
      int ordinal = 0;
      for (auto& other : labels)
        if (other == label) other += QStringLiteral("  #%1").arg(++ordinal);
    }
    int line = 0;
    for (const auto& row : plan_.rows) {
      const auto name = row.name.empty() ? QStringLiteral("Deleted object") : text_of(row.name);
      auto* part = new QLabel(name, table_);
      auto* target_box = new QComboBox(table_);
      target_box->setObjectName(QStringLiteral("animation.clip.apply.part"));
      target_box->setAccessibleName(QStringLiteral("Object for %1").arg(name));
      bind_attribute_help(target_box, QStringLiteral("animation.clip.apply.part"));
      target_box->addItem(QStringLiteral("Choose an object"), QString{});
      for (std::size_t index = 0; index < scope.size(); ++index)
        target_box->addItem(labels[qsizetype(index)], id_text(scope[index]));
      target_box->setEnabled(row.status != core::AnimationClipSlotStatus::deleted);
      auto* status = new QLabel(table_);
      status->setProperty("retargetNote", true);
      grid_->addWidget(part, line, 0);
      grid_->addWidget(new QLabel(QStringLiteral("→"), table_), line, 1);
      grid_->addWidget(target_box, line, 2);
      grid_->addWidget(status, line, 3);
      ++line;
      connect(target_box, qOverload<int>(&QComboBox::activated), this, [this, slot = row.slot, target_box] {
        std::erase_if(chosen_, [&](const core::AnimationClipBinding& pick) { return pick.slot == slot; });
        if (const auto data = target_box->currentData().toString(); !data.isEmpty())
          chosen_.push_back({slot, core::Uuid{data.toStdString()}});
        update_plan();
        if (picked_) picked_();
      });
      rows_.push_back({row.slot, target_box, status});
    }
  }
  update_plan();
}

// Every pick replans the whole binding, so rows that share an object or a channel that cannot play
// show at once.
void RetargetNameBinding::update_plan() {
  plan_ = core::animation_clip_binding_plan(editor_.session.document(), clip_, target_, chosen_);
  for (auto& row : rows_) {
    const auto found = std::ranges::find(plan_.rows, row.slot, &core::AnimationClipSlotRow::slot);
    if (found == plan_.rows.end()) continue;
    row.status->setText(status_text(found->status));
    if (std::ranges::find(chosen_, row.slot, &core::AnimationClipBinding::slot) != chosen_.end()) continue;
    const QSignalBlocker blocker(row.target);
    row.target->setCurrentIndex(found->target ? std::max(0, row.target->findData(id_text(*found->target))) : 0);
  }
  // A defined character travels by its Root part, which may sit inside it.
  root_row_->setHidden(plan_.root_channels.empty() && !editor_.session.document().characters.find(plan_.root));
  QStringList issues;
  for (std::size_t index = 0; index < plan_.unresolved.size() && index < 6; ++index)
    if (plan_.unresolved[index] != plan_.refusal) issues << QStringLiteral("⚠ ") + QString::fromStdString(plan_.unresolved[index]);
  if (plan_.unresolved.size() > 6) issues << QStringLiteral("and %1 more").arg(plan_.unresolved.size() - 6);
  issues_->setText(issues.join(QLatin1Char('\n')));
  issues_->setHidden(issues.isEmpty());
}

}  // namespace vecto::ui::windows
