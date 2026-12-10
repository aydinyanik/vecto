#include "project_storage_dialog.hpp"
#include "attribute_help.hpp"
#include <QtWidgets/QPushButton>
namespace vecto::ui::windows {
ProjectStorageDialog::ProjectStorageDialog(QWidget* parent)
    : ProductDialog(parent, QStringLiteral("Save project"),
        QStringLiteral("Choose one file for easy copying, or a folder to reuse unchanged paint files. Linked media stays external."),
        DialogTone::question) {
  setObjectName(QStringLiteral("ProjectStorageDialog"));
  auto* single = add_button(QStringLiteral("Single file"), 1, ButtonRole::primary);
  auto* folder = add_button(QStringLiteral("Project folder"), 2);
  auto* cancel = add_cancel_button();
  single->setObjectName(QStringLiteral("ProjectStorageSingle"));
  folder->setObjectName(QStringLiteral("ProjectStorageFolder"));
  cancel->setObjectName(QStringLiteral("ProjectStorageCancel"));
  bind_attribute_help(single); bind_attribute_help(folder); bind_attribute_help(cancel);
  set_default_button(single);
}
}
