#include "pixel_saved_selection_dialogs.hpp"

#include "../windows/attribute_help.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/window_header.hpp"
#include "vecto/core/editor.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto_desktop {
namespace {
using vecto::ui::windows::bind_attribute_help;
using vecto::ui::windows::install_title_bar;

const std::vector<vecto::core::SavedPixelSelection>& saved_selections(vecto::core::EditorServices& editor) {
  return editor.session.document().saved_pixel_selections();
}

// "Selection 1", "Selection 2"…: the first name no saved selection uses.
QString next_selection_name(vecto::core::EditorServices& editor) {
  const auto& saved = saved_selections(editor);
  for (int number = 1;; ++number) {
    const auto name = QStringLiteral("Selection %1").arg(number).toStdString();
    if (std::ranges::none_of(saved, [&](const auto& entry) { return entry.name == name; }))
      return QString::fromStdString(name);
  }
}

QDialogButtonBox* add_buttons(QDialog& dialog, QVBoxLayout& layout, const QString& accept) {
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  buttons->button(QDialogButtonBox::Ok)->setText(accept);
  layout.addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  return buttons;
}
}  // namespace

void run_save_selection_dialog(QWidget* parent, vecto::core::EditorServices& editor,
                               vecto::ui::windows::ProductCanvas& canvas) {
  QDialog dialog(parent);
  dialog.setWindowTitle(QStringLiteral("Save Selection"));
  auto* layout = new QVBoxLayout(&dialog);
  auto* form = new QFormLayout;
  layout->addLayout(form);
  auto* name = new QLineEdit(next_selection_name(editor), &dialog);
  name->setObjectName(QStringLiteral("PixelSelectionSaveName"));
  name->setAccessibleName(QStringLiteral("Name"));
  name->setMaxLength(int(vecto::core::kMaximumSavedSelectionName));
  name->setMinimumWidth(220);
  name->selectAll();
  bind_attribute_help(name, QStringLiteral("PixelSelectionSaveName"));
  form->addRow(QStringLiteral("Name"), name);
  auto* buttons = add_buttons(dialog, *layout, QStringLiteral("Save"));
  QObject::connect(name, &QLineEdit::textChanged, &dialog, [buttons](const QString& text) {
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.trimmed().isEmpty());
  });
  install_title_bar(dialog, {}, true);
  if (dialog.exec() != QDialog::Accepted) return;
  (void)canvas.save_pixel_selection(name->text());
}

void run_load_selection_dialog(QWidget* parent, vecto::core::EditorServices& editor,
                               vecto::ui::windows::ProductCanvas& canvas) {
  if (saved_selections(editor).empty()) return;
  QDialog dialog(parent);
  dialog.setWindowTitle(QStringLiteral("Load Selection"));
  auto* layout = new QVBoxLayout(&dialog);
  auto* form = new QFormLayout;
  layout->addLayout(form);

  auto* saved = new QComboBox(&dialog);
  saved->setObjectName(QStringLiteral("PixelSelectionSavedName"));
  saved->setAccessibleName(QStringLiteral("Selection"));
  saved->setMinimumWidth(220);
  bind_attribute_help(saved, QStringLiteral("PixelSelectionSavedName"));
  // Items carry the saved selection's id; names may change between runs.
  const auto fill = [&] {
    saved->clear();
    for (const auto& entry : saved_selections(editor))
      saved->addItem(QString::fromStdString(entry.name), QString::fromStdString(entry.id.text()));
  };
  fill();
  form->addRow(QStringLiteral("Selection"), saved);

  auto* operation = new QComboBox(&dialog);
  operation->setObjectName(QStringLiteral("PixelSelectionLoadOperation"));
  operation->setAccessibleName(QStringLiteral("Operation"));
  operation->addItems({QStringLiteral("Replace"), QStringLiteral("Add"), QStringLiteral("Subtract"),
                       QStringLiteral("Intersect")});
  // Order matches vecto::core::PixelSelectionCombine; starts at the bar's Combination.
  operation->setCurrentIndex(static_cast<int>(canvas.pixel_selection_options().combine));
  bind_attribute_help(operation, QStringLiteral("PixelSelectionLoadOperation"));
  form->addRow(QStringLiteral("Operation"), operation);

  auto* invert = new QCheckBox(QStringLiteral("Invert"), &dialog);
  invert->setObjectName(QStringLiteral("PixelSelectionLoadInvert"));
  bind_attribute_help(invert, QStringLiteral("PixelSelectionLoadInvert"));
  form->addRow(invert);

  auto* buttons = add_buttons(dialog, *layout, QStringLiteral("Load"));
  auto* remove = buttons->addButton(QStringLiteral("Delete"), QDialogButtonBox::ResetRole);
  remove->setObjectName(QStringLiteral("PixelSelectionDeleteSaved"));
  bind_attribute_help(remove, QStringLiteral("PixelSelectionDeleteSaved"));
  QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
    if (saved->currentIndex() < 0) return;
    (void)canvas.delete_saved_pixel_selection(saved->currentData().toString());
    fill();
    if (saved->count() == 0) dialog.reject();
  });
  install_title_bar(dialog, {}, true);
  if (dialog.exec() != QDialog::Accepted || saved->currentIndex() < 0) return;
  (void)canvas.load_saved_pixel_selection(saved->currentData().toString(),
                                          static_cast<vecto::core::PixelSelectionCombine>(operation->currentIndex()),
                                          invert->isChecked());
}

}  // namespace vecto_desktop
