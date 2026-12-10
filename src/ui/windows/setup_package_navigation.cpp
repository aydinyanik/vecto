#include "setup_package_navigation.hpp"
#include "hierarchy_tree.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include <QtWidgets/QMenu>
#include "vecto/application/setup_package.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
void add_setup_package_actions(QMenu& menu, std::function<void()> contents,
    std::function<void()> interface, std::function<void()> unpack) {
  menu.setToolTipsVisible(true);
  const auto add = [&](const QString& label, const QString& name, const QString& help, std::function<void()> run) {
    auto* action = menu.addAction(label); action->setObjectName(name);
    action->setToolTip(attribute_tooltip(help));
    QObject::connect(action, &QAction::triggered, &menu, std::move(run));
  };
  add(QStringLiteral("Edit Contents"), QStringLiteral("SetupPackageEditContents"),
      QStringLiteral("library.setup_preset.edit_contents"), std::move(contents));
  add(QStringLiteral("Edit Interface…"), QStringLiteral("SetupPackageEditInterface"),
      QStringLiteral("library.setup_preset.edit_custom"), std::move(interface));
  add(QStringLiteral("Unpack to Hierarchy"), QStringLiteral("SetupPackageUnpack"),
      QStringLiteral("library.setup_preset.unpack"), std::move(unpack));
}
SetupPackageNavigation::SetupPackageNavigation(core::EditorServices& editor, HierarchyTree& tree, QWidget* parent)
    : QWidget(parent), editor_(editor), tree_(tree) {
  auto* layout = new QHBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  back_ = new QPushButton(this); back_->setObjectName(QStringLiteral("SetupPackageReturn"));
  bind_attribute_help(back_, QStringLiteral("library.setup_preset.return"));
  layout->addWidget(back_);
  connect(back_, &QPushButton::clicked, this, &SetupPackageNavigation::leave);
  refresh();
}
void SetupPackageNavigation::enter(const core::Uuid& owner) {
  if (!tree_.hierarchyModel().set_package_scope(owner)) return;
  if (path_.empty() || path_.back() != owner) path_.push_back(owner);
  tree_.syncRows(); tree_.expandAll(); refresh();
}
void SetupPackageNavigation::leave() {
  if (path_.empty()) return;
  const auto owner = path_.back(); path_.pop_back();
  while (!path_.empty() && !application::setup_package(editor_.session.document(), path_.back())) path_.pop_back();
  (void)tree_.hierarchyModel().set_package_scope(path_.empty() ? std::nullopt : std::optional{path_.back()});
  if (editor_.session.document().contains_node(owner)) (void)editor_.session.set_selection(owner);
  tree_.syncRows(false, true); tree_.expandAll(); refresh();
  if (selection_changed) selection_changed();
}
void SetupPackageNavigation::refresh() {
  const auto& scope = tree_.hierarchyModel().package_scope();
  if (!scope) path_.clear();
  setVisible(scope.has_value());
  if (scope) back_->setText(QStringLiteral("← %1 — Editing %2")
      .arg(path_.size() > 1 ? QString::fromStdString(std::string(editor_.session.document().name_of(path_[path_.size()-2]))) : QStringLiteral("Scene"),
           QString::fromStdString(std::string(editor_.session.document().name_of(*scope)))));
}
}
