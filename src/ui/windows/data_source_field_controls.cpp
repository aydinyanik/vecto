// Data Source Field inspector rows (docs/features/data-sources.md 9.3): the Source and Column
// Title menus (structural, one undo step each) and the keyable row settings; the Remap tab adds
// Remap, Input and Output ranges and Clamp beside the Field's existing Invert and curve.
#include "effector_field_controls.hpp"

#include "attribute_help.hpp"
#include "data_source_ui.hpp"
#include "data_source_url.hpp"
#include "file_browser_dialog.hpp"
#include "menu_button.hpp"
#include "../../evaluation/clone_space_sources.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/references.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>

#include <memory>
#include <string>

namespace vecto::ui::windows {
namespace {

MenuButton* data_menu(std::string_view id, const QString& accessible, QWidget* parent) {
  auto* button = new MenuButton(parent);
  button->setObjectName(QString::fromUtf8(id.data(), static_cast<int>(id.size())));
  button->setAccessibleName(accessible);
  button->setFocusPolicy(Qt::StrongFocus);
  bind_attribute_help(button, button->objectName());
  return button;
}

// Known limit (9.7): a Text reading this Field per clone inside a Cloner whose Effectors delay
// clones (Time Offset) shows those clones as Same for All.
bool time_offset_copies(const core::Document& document, const core::Uuid& field) {
  for (const auto& text : document.texts())
    for (const auto& layer : text.field_assignments) {
      if (layer.field_id != field || layer.clone_space == core::FieldCloneSpace::document) continue;
      for (auto cloner = core::nearest_cloner(document, text.id); cloner; cloner = core::nearest_cloner(document, *cloner)) {
        const auto* generate = document.find_generate_modifier(*cloner);
        if (!generate) continue;
        for (const auto& assignment : generate->cloner_effectors) {
          const auto* effector = document.find_effector(assignment.effector_id);
          if (effector && effector->enabled && assignment.strength != 0.0 && effector->channels.time_offset != 0.0)
            return true;
        }
      }
    }
  return false;
}

}  // namespace

void EffectorFieldPropertyControls::build_data_source_field(QFormLayout& form, const vecto::core::FieldIntent& field) {
  const auto& document = editor_.session.document();
  const auto& store = editor_.data_sources.store();
  const auto& settings = field.data_source;
  const auto* entry = store.find(settings.source);
  const auto* table = entry && entry->table ? entry->table.get() : nullptr;
  // Picks apply after the menu closes: the edit rebuilds the inspector holding the menu.
  const auto later = [this](std::string_view id, std::string value) {
    QTimer::singleShot(0, this, [this, property = std::string(id), value = std::move(value)] {
      apply(property, value);
    });
  };

  add_group(form, QStringLiteral("Data"));
  auto* source = data_menu(core::kFieldDataSourceSource, QStringLiteral("Data Source"), form.parentWidget());
  fill_data_source_menu(*source, document, store, settings.source, true, [later](core::Uuid id) {
    later(core::kFieldDataSourceSource, id.text());
  });
  // Browse… and Paste URL… add a source (its own undo step) and then read it.
  auto* menu = source->menu();
  menu->addSeparator();
  auto* browse = menu->addAction(QStringLiteral("Browse…"));
  connect(browse, &QAction::triggered, this, [this] {
    QTimer::singleShot(0, this, [this] {
      const auto folder = editor_.references.document_path().empty()
          ? QString{}
          : QString::fromStdString(core::reference_utf8_path(editor_.references.document_path().parent_path()));
      const auto file = run_file_browser(window(), {.mode = FileBrowserMode::open,
                                                    .title = QStringLiteral("Data Source Field file"),
                                                    .filters = QStringLiteral("Data files (*.csv *.tsv *.txt);;All files (*)"),
                                                    .current_path = folder});
      if (file.isEmpty()) return;
      core::Uuid created;
      const auto result = editor_.data_sources.add_file(file.toUtf8().toStdString(), &created);
      if (!result.ok) {
        failed_(QString::fromStdString(result.message));
        return;
      }
      apply(core::kFieldDataSourceSource, created.text());
    });
  });
  auto* paste = menu->addAction(QStringLiteral("Paste URL…"));
  connect(paste, &QAction::triggered, this, [this] {
    QTimer::singleShot(0, this, [this] {
      const auto text = prompt_data_url(window(), QStringLiteral("Data Source Field URL"));
      if (!text) return;
      add_data_url(this, editor_, *text, [this](const core::ActionResult& result, const core::Uuid& created) {
        if (!result.ok) {
          failed_(QString::fromStdString(result.message));
          return;
        }
        apply(core::kFieldDataSourceSource, created.text());
      });
    });
  });
  source->setEnabled(true);
  form.addRow(property_label(QStringLiteral("Source"), source, core::kFieldDataSourceSource, form.parentWidget()), source);

  auto* column = data_menu(core::kFieldDataSourceColumn, QStringLiteral("Column Title"), form.parentWidget());
  fill_data_column_menu(*column, table, settings.column, false, [later](core::GraphDataColumn picked) {
    later(core::kFieldDataSourceColumn, picked.title);
  });
  form.addRow(property_label(QStringLiteral("Column Title"), column, core::kFieldDataSourceColumn, form.parentWidget()),
              column);
  // What the Field reads: the source's size, or why it reads nothing.
  auto* status = new QLabel(form.parentWidget());
  status->setObjectName(QStringLiteral("field.data_source.status"));
  status->setWordWrap(true);
  status->setText(settings.source.empty() ? QStringLiteral("Choose a Data Source and a column.")
                  : !document.data.find(settings.source) ? QStringLiteral("The source was removed.")
                  : !table ? data_source_status_line(entry)
                  : settings.column.title.empty() ? QStringLiteral("Choose a column.")
                  : data_source_size(entry));
  bind_attribute_help(status, status->objectName());
  form.addRow(QString{}, status);
  // Text Output (9.5): the text the first clone shows, as the Fields list will print it.
  if (table && settings.output == core::DataSourceFieldOutput::text && !settings.column.title.empty()) {
    const auto column = core::resolve_data_column(*table, settings.column).column;
    const auto read = column ? core::read_data_source_field(settings, *table, *column, entry->decimal, 0)
                             : core::DataSourceFieldRead{};
    auto* preview = new QLabel(form.parentWidget());
    preview->setObjectName(QStringLiteral("field.data_source.text_preview"));
    preview->setWordWrap(true);
    preview->setTextFormat(Qt::PlainText);
    preview->setText(read.text ? QStringLiteral("First clone: %1").arg(QString::fromStdString(*read.text))
                               : QStringLiteral("First clone: no row"));
    bind_attribute_help(preview, preview->objectName());
    form.addRow(QString{}, preview);
  }
  if (time_offset_copies(document, field.id)) {
    auto* warning = new QLabel(QStringLiteral("Clones with a Time Offset show the shared row (Same for All)."),
                               form.parentWidget());
    warning->setObjectName(QStringLiteral("field.data_source.clone_warning"));
    warning->setWordWrap(true);
    bind_attribute_help(warning, warning->objectName());
    form.addRow(QString{}, warning);
  }
  // Text drives a Text object's Text Content per clone (route B, data-sources.md 9.6).
  add_combo(form, QStringLiteral("Output"), "field.data_source.output",
            {{"number", "Number"}, {"color", "Color"}, {"text", "Text"}});
  add_check(form, QStringLiteral("Factorize"), "field.data_source.factorize");

  add_group(form, QStringLiteral("Rows"));
  add_check(form, QStringLiteral("Fixed Row"), "field.data_source.fixed_row");
  add_numbers(form, {QStringLiteral("Row Index"), "field.data_source.row_index"},
              {QStringLiteral("Row Offset"), "field.data_source.row_offset"});
  add_numbers(form, {QStringLiteral("Every Nth Row"), "field.data_source.every_nth"},
              {QStringLiteral("Row Count"), "field.data_source.row_count"});
  add_check(form, QStringLiteral("Interpolate"), "field.data_source.interpolate");
  add_check(form, QStringLiteral("Wrap Rows"), "field.data_source.wrap_rows");
}

void EffectorFieldPropertyControls::build_data_source_remap(QFormLayout& form) {
  add_check(form, QStringLiteral("Remap"), "field.data_source.remap");
  add_numbers(form, {QStringLiteral("Input Min"), "field.data_source.input_low"},
              {QStringLiteral("Input Max"), "field.data_source.input_high"});
  add_numbers(form, {QStringLiteral("Output Min"), "field.data_source.output_low"},
              {QStringLiteral("Output Max"), "field.data_source.output_high"});
  add_check(form, QStringLiteral("Clamp"), "field.data_source.clamp");
}

}  // namespace vecto::ui::windows
