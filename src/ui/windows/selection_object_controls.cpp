#include "selection_object_controls.hpp"
#include "selection_rule_list.hpp"
#include "attribute_help.hpp"
#include "attribute_group_header.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/selection_object.hpp"
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollBar>
#include <QtCore/QSet>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <QtGui/QKeyEvent>
#include <array>
#include <algorithm>

namespace vecto::ui::windows {
SelectionObjectControls::SelectionObjectControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), failed_(std::move(failed)),
      edit_(editor_, failed_, [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
      }) {
  setObjectName(QStringLiteral("selectionObjectControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setAlignment(Qt::AlignTop);
  auto* form = new QFormLayout;
  layout->addLayout(form);
  const auto field = [&](const char* id, const QString& label) {
    auto* text = new SelectionRuleList(editor_, id, changed_, failed_, this);
    form->addRow(label, text);
    text->edited = [this, id, text] { stream(id, text); };
    text->committed = [this, id, text] { submit(id, text); };
    text->canceled = [this] { edit_.cancel(); refresh(); };
    return text;
  };
  include_ = field("selection.include", QStringLiteral("Include"));
  exclude_ = field("selection.exclude", QStringLiteral("Exclude"));
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Resolved Members"), this));
  count_ = new QLabel(this);
  layout->addWidget(count_);
  members_ = new QTreeWidget(this);
  members_->setObjectName(QStringLiteral("selectionResolvedMembers"));
  members_->setHeaderLabels({QStringLiteral("Object Path"), QStringLiteral("Source")});
  members_->setRootIsDecorated(false);
  members_->setMinimumHeight(160);
  members_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  bind_attribute_help(members_, QStringLiteral("selection.members"));
  layout->addWidget(members_);
  auto* select = new QPushButton(QStringLiteral("Select Members"), this);
  select->setObjectName(QStringLiteral("selectionSelectMembers"));
  bind_attribute_help(select, QStringLiteral("selection.select_members"));
  layout->addWidget(select);
  connect(select, &QPushButton::clicked, this, [this] {
    std::vector<core::Uuid> ids;
    const auto chosen = members_->selectedItems();
    for (int row = 0; row < members_->topLevelItemCount(); ++row) {
      auto* item = members_->topLevelItem(row);
      if (chosen.empty() || item->isSelected()) ids.emplace_back(item->data(0, Qt::UserRole).toString().toStdString());
    }
    const auto result = editor_.session.set_selection(std::move(ids));
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
}
SelectionObjectControls::~SelectionObjectControls() {
  edit_.cancel([](const core::ActionResult&) {});
}
void SelectionObjectControls::stream(const char* property, SelectionRuleList* field) {
  std::string error;
  if (!core::valid_selection_rules(field->text().toStdString(), &error)) {
    preview_key_.clear();
    count_->setText(QString::fromStdString(error)); // Retain the last valid preview while a path is incomplete.
    return;
  }
  if (!edit_.begin("Edit Selection Rule")) return;
  if (!edit_.check(editor_.properties.stream_properties({{property, field->text().toStdString()}}))) return;
  refresh();
  preview_();
}
void SelectionObjectControls::submit(const char* property, SelectionRuleList* field) {
  if (!field->isModified()) return;
  std::string error;
  if (!core::valid_selection_rules(field->text().toStdString(), &error)) {
    field->setModified(false);
    edit_.cancel();
    refresh();
    count_->setText(QString::fromStdString(error));
    return;
  }
  stream(property, field);
  field->setModified(false);
  edit_.commit();
}
int SelectionObjectControls::refresh() {
  if (edit_.stale()) {
    edit_.release(); include_->setModified(false); exclude_->setModified(false);
  }
  static constexpr std::array<std::string_view, 1> prefixes{"selection."};
  const auto properties = editor_.properties.common_properties({}, prefixes);
  for (const auto& p : properties) {
    auto* field = p.id == "selection.include" ? include_ : exclude_;
    if (field->isModified()) continue;
    const QSignalBlocker block(field);
    field->setText(p.common_value && std::holds_alternative<std::string>(*p.common_value)
        ? QString::fromStdString(std::get<std::string>(*p.common_value)) : QString{}, p.mixed);
  }
  const auto& doc = editor_.session.document();
  std::string key = doc.id().text() + ":" + std::to_string(doc.mutation_revision()) + ":" +
      std::to_string(editor_.session.document_restore_generation());
  for (const auto& id : editor_.session.inspected_selection().ordered) key += id.text();
  if (key == preview_key_) return 1;
  preview_key_ = std::move(key);
  QSet<QString> selected;
  for (auto* row : members_->selectedItems()) selected.insert(row->data(0, Qt::UserRole).toString());
  const auto scroll = members_->verticalScrollBar()->value();
  members_->clear();
  std::vector<core::Uuid> seen;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    for (const auto& member : core::resolve_selection_object(doc, id).members)
      if (std::ranges::find(seen, member) == seen.end()) seen.push_back(member);
  const auto roots = doc.hierarchy_roots(seen);
  for (const auto& member : seen) {
    const bool root = std::ranges::find(roots, member) != roots.end();
    auto* row = new QTreeWidgetItem(members_, {QString::fromStdString(core::selection_object_path(doc, member)),
        root ? QStringLiteral("Hierarchy root") : QStringLiteral("Included by ancestor")});
    const auto id = QString::fromStdString(member.text());
    row->setData(0, Qt::UserRole, id);
    row->setSelected(selected.contains(id));
  }
  count_->setText(QStringLiteral("%1 members · %2 source hierarchies").arg(seen.size()).arg(roots.size()));
  members_->verticalScrollBar()->setValue(scroll);
  members_->resizeColumnToContents(0);
  return 1;
}
}
