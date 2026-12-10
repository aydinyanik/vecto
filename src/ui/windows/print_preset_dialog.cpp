#include "print_preset_dialog.hpp"
#include "../desktop/print_controller.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include <QtCore/QJsonArray>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QHBoxLayout>
#include <exception>
#include <utility>

namespace vecto_desktop {
namespace {
using namespace vecto::ui::windows;
void help(QWidget* widget, const char* id, const QString& label) {
  widget->setObjectName(QString::fromLatin1(id));
  widget->setAccessibleName(label);
  bind_attribute_help(widget, QString::fromLatin1(id), {}, label);
}
std::optional<QString> preset_name(QWidget* parent, const QString& title, const QString& initial) {
  TextPromptDialog prompt(parent, title, "Preset name (1–80 characters)", initial, "Save name");
  prompt.setObjectName("PrintPresetName");
  auto* confirm = prompt.findChild<QPushButton*>("dialogConfirm");
  help(prompt.findChild<QLineEdit*>("dialogTextField"), "print.preset_name", "Print preset name");
  for (auto* button : prompt.findChildren<QPushButton*>())
    help(button, button == confirm ? "print.preset_name_confirm" : "print.preset_cancel", button->text());
  if (prompt.exec() != QDialog::Accepted) return {};
  return prompt.text_value().trimmed();
}
}

std::optional<QJsonObject> show_print_presets(QWidget* parent, PrintController& controller,
                                            const QString& captured_job) {
  ProductDialog dialog(parent, "Print presets",
      "Apply replaces layout, copies and bleed settings, switches to PDF, and resets artboard quantities to one. "
      "Your checked artboards stay selected. Printer identity and trays are not stored.", DialogTone::question);
  dialog.setObjectName("PrintPresets");
  dialog.setMinimumWidth(620);
  auto* body = new QWidget(&dialog);
  auto* rows = new QVBoxLayout(body);
  rows->setContentsMargins(0, 0, 0, 0);
  auto* list = new QListWidget(body);
  help(list, "print.preset_list", "Saved portable print layouts");
  list->setMinimumHeight(180);
  rows->addWidget(list);
  auto* summary = new QLabel(body);
  summary->setWordWrap(true);
  summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
  rows->addWidget(summary);
  auto* status = new QLabel(body);
  status->setWordWrap(true);
  rows->addWidget(status);
  auto* actions = new QHBoxLayout;
  const auto button = [&](const QString& label, const char* id) {
    auto* control = new QPushButton(label, body);
    control->setAutoDefault(false);
    control->setDefault(false);
    help(control, id, label);
    actions->addWidget(control);
    return control;
  };
  auto* save = button("Save captured layout", "print.preset_save");
  auto* rename = button("Rename", "print.preset_rename");
  auto* duplicate = button("Duplicate", "print.preset_duplicate");
  auto* remove = button("Delete", "print.preset_delete");
  rows->addLayout(actions);
  auto* files = new QHBoxLayout;
  auto* import_file = new QPushButton("Import…", body);
  auto* export_file = new QPushButton("Export…", body);
  for (auto* control : {import_file, export_file}) {
    control->setAutoDefault(false);
    control->setDefault(false);
    files->addWidget(control);
  }
  help(import_file, "print.preset_import", "Import print preset");
  help(export_file, "print.preset_export", "Export print preset");
  files->addStretch();
  rows->addLayout(files);
  dialog.add_body(body);
  auto* apply = dialog.add_button("Apply layout", QDialog::Accepted, ProductDialog::ButtonRole::primary);
  auto* close = dialog.add_cancel_button("Close");
  help(apply, "print.preset_apply", "Apply selected portable layout");
  help(close, "print.preset_close", "Close print presets");
  dialog.set_default_button(close);
  QJsonArray entries;
  const auto selected = [&]() {
    const auto row = list->currentRow();
    return row >= 0 && row < entries.size() ? entries[row].toObject() : QJsonObject{};
  };
  const auto selection_changed = [&] {
    const auto entry = selected();
    const bool available = !entry.isEmpty();
    apply->setEnabled(available);
    duplicate->setEnabled(available);
    export_file->setEnabled(available);
    rename->setEnabled(available && !entry.value("builtin").toBool());
    remove->setEnabled(available && !entry.value("builtin").toBool());
    const auto s = entry.value("settings").toObject();
    summary->setText(available ? QStringLiteral("PDF · %1 × %2 mm · %3 · %4 · %5 copies · %6 · bleed %7 mm")
        .arg(s.value("paper_width_mm").toDouble(), 0, 'f', 2)
        .arg(s.value("paper_height_mm").toDouble(), 0, 'f', 2)
        .arg(s.value("layout").toString(), s.value("scaling").toString())
        .arg(s.value("copies").toInt()).arg(s.value("sides").toString())
        .arg(s.value("bleed_mm").toDouble(), 0, 'f', 2) : QString{});
  };
  QObject::connect(list, &QListWidget::currentRowChanged, &dialog, selection_changed);
  const auto refresh = [&](const QString& wanted) {
    const auto description = controller.request("describe");
    entries = description.value("presets").toArray();
    list->clear();
    int row = 0;
    for (int i = 0; i < entries.size(); ++i) {
      const auto entry = entries[i].toObject();
      const auto label = entry.value("name").toString();
      list->addItem(label + (entry.value("builtin").toBool() ? " (built-in)" : ""));
      if (label == wanted) row = i;
    }
    list->setCurrentRow(entries.isEmpty() ? -1 : row);
    save->setEnabled(!captured_job.isEmpty());
    status->setText(description.value("presets_diagnostic").toString());
    selection_changed();
  };
  const auto edit = [&](const QString& operation, QJsonObject parameters) {
    try {
      parameters.insert("kind", operation);
      const auto result = controller.request("preset", parameters);
      refresh(result.value("preset_result").toString());
    } catch (const std::exception& e) { status->setText(QString::fromUtf8(e.what())); }
  };
  QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
    if (const auto entered = preset_name(&dialog, "Save captured print layout", "My print layout"))
      edit("save", {{"job", captured_job}, {"name", *entered}});
  });
  for (const auto& action : {std::pair{rename, QStringLiteral("rename")},
                             std::pair{duplicate, QStringLiteral("duplicate")}}) {
    QObject::connect(action.first, &QPushButton::clicked, &dialog, [&, operation = action.second] {
      const auto label = selected().value("name").toString();
      if (const auto entered = preset_name(&dialog, operation == "rename" ? "Rename print preset" : "Duplicate print preset",
          operation == "rename" ? label : label + " copy"))
        edit(operation, {{"name", label}, {"new_name", *entered}});
    });
  }
  QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
    const auto label = selected().value("name").toString();
    ProductDialog confirm(&dialog, "Delete print preset?", "Delete “" + label + "”? Artwork and the current job are unchanged.",
        DialogTone::warning);
    confirm.setObjectName("PrintPresetDelete");
    auto* yes = confirm.add_button("Delete preset", QDialog::Accepted, ProductDialog::ButtonRole::destructive);
    auto* no = confirm.add_cancel_button();
    help(yes, "print.preset_delete_confirm", "Delete selected saved preset");
    help(no, "print.preset_cancel", "Keep saved preset");
    confirm.set_default_button(no);
    if (confirm.exec() == QDialog::Accepted) edit("delete", {{"name", label}});
  });
  QObject::connect(import_file, &QPushButton::clicked, &dialog, [&] {
    FileBrowserRequest request;
    request.mode = FileBrowserMode::open;
    request.title = "Import portable print preset";
    request.filters = "JSON (*.json)";
    const auto path = run_file_browser(&dialog, request);
    if (!path.isEmpty()) edit("import", {{"path", path}});
  });
  QObject::connect(export_file, &QPushButton::clicked, &dialog, [&] {
    FileBrowserRequest request;
    request.mode = FileBrowserMode::save;
    request.title = "Export print preset (new filename)";
    request.filters = "JSON (*.json)";
    request.suggested_name = "Print-preset.json";
    const auto path = run_file_browser(&dialog, request);
    if (!path.isEmpty()) edit("export", {{"name", selected().value("name")}, {"path", path}});
  });
  refresh({});
  if (dialog.exec() != QDialog::Accepted || selected().isEmpty()) return {};
  return selected().value("settings").toObject();
}
}  // namespace vecto_desktop
