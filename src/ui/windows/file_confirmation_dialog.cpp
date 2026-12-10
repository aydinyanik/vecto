#include "file_confirmation_dialog.hpp"
#include "attribute_help.hpp"

#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
namespace {

struct ConfirmationText {
  QString title;
  QString message;
  QString confirm;
  QString discard = QStringLiteral("Don't Save");
  QString discard_tip;
  QStringView icon;
};

ConfirmationText confirmation_text(FileConfirmationDialog::Action action, const QString& file_name) {
  using Action = FileConfirmationDialog::Action;
  ConfirmationText text;
  switch (action) {
    case Action::CloseProject:
      text.title = QStringLiteral("Close project?");
      text.message = QStringLiteral("Save changes to \"%1\" before closing?").arg(file_name);
      text.confirm = QStringLiteral("Save + Close");
      text.discard = QStringLiteral("Discard");
      text.discard_tip = QStringLiteral("Close this project without saving its changes");
      text.icon = u"file";
      break;
    case Action::Close:
      text.title = QStringLiteral("Close Vecto?");
      text.message = QStringLiteral(
          "You have unsaved changes in your project.\nWhat would you like to do?");
      text.confirm = QStringLiteral("Save + Close");
      text.discard = QStringLiteral("Close");
      text.discard_tip = QStringLiteral("Close without saving changes");
      text.icon = u"square-arrow-right-exit";
      break;
    case Action::New:
      text.title = QStringLiteral("Create a new document?");
      text.message = QStringLiteral(
          "You have unsaved changes in your project.\nSave them before creating a new document?");
      text.confirm = QStringLiteral("Save + New");
      text.discard_tip = QStringLiteral("Create a new document without saving changes");
      text.icon = u"file-plus";
      break;
    case Action::Open:
      text.title = QStringLiteral("Open another document?");
      text.message = QStringLiteral(
          "You have unsaved changes in your project.\nSave them before opening another document?");
      text.confirm = QStringLiteral("Save + Open");
      text.discard_tip = QStringLiteral("Open the document without saving current changes");
      text.icon = u"folder-open";
      break;
    case Action::Replace:
      text.title = QStringLiteral("Replace file?");
      text.message = QStringLiteral(
          "\"%1\" already exists.\nReplacing it will overwrite its contents.").arg(file_name);
      text.confirm = QStringLiteral("Replace");
      text.icon = u"save";
      break;
  }
  return text;
}

}  // namespace

FileConfirmationDialog::FileConfirmationDialog(Action action, QWidget* parent, const QString& file_name)
    : ProductDialog(parent, confirmation_text(action, file_name).title,
                    confirmation_text(action, file_name).message, DialogTone::question,
                    confirmation_text(action, file_name).icon) {
  const auto text = confirmation_text(action, file_name);
  const bool replacing = action == Action::Replace;
  setObjectName(QStringLiteral("fileConfirmationDialog"));
  if (replacing) message_label()->setToolTip(file_name);
  auto* confirm = add_button(text.confirm, Confirm, ButtonRole::primary,
                             action == Action::CloseProject ? QStringView{} : u"save");
  confirm->setObjectName(QStringLiteral("confirmFileAction"));
  if (action == Action::CloseProject) bind_attribute_help(confirm, QStringLiteral("SaveCloseProject"));
  if (!replacing) {
    auto* discard = add_button(text.discard, Discard);
    discard->setObjectName(QStringLiteral("discardChanges"));
    discard->setToolTip(text.discard_tip);
    discard->setAccessibleDescription(text.discard_tip);
    if (action == Action::CloseProject) bind_attribute_help(discard, QStringLiteral("DiscardProjectClose"));
  }
  auto* cancel = add_cancel_button();
  cancel->setObjectName(QStringLiteral("cancelFileAction"));
  if (action == Action::CloseProject) bind_attribute_help(cancel, QStringLiteral("CancelProjectClose"));
  set_default_button(action == Action::Close ? confirm : cancel);
}

}  // namespace vecto::ui::windows
