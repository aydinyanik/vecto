#include "inspector_refresh.hpp"
#include "point_selection_tag_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"

namespace vecto::ui::windows {

PointSelectionTagControls::PointSelectionTagControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> activate_nodes, std::function<void(QString)> failed,
    QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      activate_nodes_(std::move(activate_nodes)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("PointSelectionTagControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setAlignment(Qt::AlignTop);
  layout->setSizeConstraint(QLayout::SetMinimumSize);
  layout->setSpacing(8);
  auto* title = new AttributeGroupTitle(QStringLiteral("Point Selection Tags"), this);
  layout->addWidget(title);
  create_ = button(layout, "Create from selected anchors", "PointTagCreate", [this] {
    return editor_.point_tags.create_point_selection_tag();
  });
  create_->setToolTip(QStringLiteral(
      "One authored Curve only. Anchors are supported; handles, generated results and Point Clouds are not."));
  name_ = new QLineEdit(this);
  name_->setObjectName(QStringLiteral("PointTagName"));
  name_->setAccessibleName(QStringLiteral("Point Selection Tag name"));
  name_->setMaxLength(256);
  bind_property_reset(name_, [this] {
    finish(editor_.point_tags.rename_point_selection_tag("Point Selection"));
  });
  name_->setMinimumHeight(28);
  name_->installEventFilter(this);
  layout->addWidget(name_);
  connect(name_, &QLineEdit::editingFinished, this, [this] {
    if (name_->isModified() && editor_.point_tags.active_point_selection_tag() &&
        name_target_ == editor_.point_tags.active_point_selection_tag()->id &&
        name_->text().toStdString() != editor_.point_tags.active_point_selection_tag()->name)
      finish(editor_.point_tags.rename_point_selection_tag(name_->text().trimmed().toStdString()));
  });
  count_ = new QLabel(this); count_->setObjectName(QStringLiteral("PointTagCount"));
  layout->addWidget(count_);
  state_ = new QLabel(this); state_->setWordWrap(true);
  state_->setObjectName(QStringLiteral("PointTagState")); layout->addWidget(state_);
  edit_ = button(layout, "Edit membership", "PointTagEdit", [this] {
    const bool enabled = !editor_.point_tags.point_tag_editing();
    if (enabled) activate_nodes_();
    return editor_.point_tags.set_point_tag_editing(enabled);
  });
  members_.push_back(edit_);
  members_.push_back(button(layout, "Replace from current point selection", "PointTagStore",
      [this] { return editor_.point_tags.store_point_selection_in_tag(); }));
  members_.push_back(button(layout, "Restore as current point selection", "PointTagRestore", [this] {
    activate_nodes_(); return editor_.point_tags.restore_point_selection_from_tag();
  }));
  members_.push_back(button(layout, "Clear", "PointTagClear", [this] {
    return editor_.point_tags.edit_point_tag_members(core::PointMembershipAction::clear);
  }));
  members_.push_back(button(layout, "Invert", "PointTagInvert", [this] {
    return editor_.point_tags.edit_point_tag_members(core::PointMembershipAction::invert);
  }));
  // The two short membership commands share a row; longer labels keep their own.
  pair_property_rows(layout, members_[members_.size() - 2], members_.back());
  refresh();
}

void PointSelectionTagControls::refresh() {
  const auto* tag = editor_.point_tags.active_point_selection_tag();
  const auto owner = editor_.session.inspected_selection().primary;
  const bool supported = owner && editor_.session.inspected_selection().ordered.size() == 1 &&
      editor_.session.document().find_path(*owner);
  const bool locked = owner && (editor_.session.document().effective_lock(*owner, core::LockScope::transform) ||
      editor_.session.document().effective_lock(*owner, core::LockScope::selection));
  create_->setEnabled(supported && !locked);
  name_->setEnabled(tag && !locked);
  const auto target = tag ? tag->id : core::Uuid{};
  if (name_target_ != target || !InspectorRefresh::preserve_pending_input(name_, editor_)) {
    name_target_ = target;
    name_->setText(tag ? QString::fromStdString(tag->name) : QString{});
  }
  count_->setText(tag ? QStringLiteral("%1 anchor members").arg(tag->members.size())
                     : QStringLiteral("No tag selected"));
  const bool editing = editor_.point_tags.point_tag_editing();
  edit_->setText(editing ? QStringLiteral("Done editing membership (Esc)")
                        : QStringLiteral("Edit membership"));
  state_->setVisible(editing);
  state_->setText(QStringLiteral("Editing membership"));
  for (auto* control : members_) control->setEnabled(tag && !locked);
}

bool PointSelectionTagControls::eventFilter(QObject* watched, QEvent* event) {
  if (watched == name_ && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    const auto* tag = editor_.point_tags.active_point_selection_tag();
    name_->setText(tag ? QString::fromStdString(tag->name) : QString{});
    return true;
  }
  return QWidget::eventFilter(watched, event);
}

QPushButton* PointSelectionTagControls::button(QVBoxLayout* layout, const char* text, const char* name,
                    std::function<core::ActionResult()> action) {
  auto* result = new QPushButton(QString::fromUtf8(text), this);
  result->setObjectName(QString::fromLatin1(name));
  result->setMinimumHeight(28);
  result->setAccessibleName(result->text()); layout->addWidget(result);
  connect(result, &QPushButton::clicked, this, [this, action = std::move(action)] { finish(action()); });
  return result;
}

void PointSelectionTagControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  refresh(); changed_();
}

}  // namespace vecto::ui::windows
