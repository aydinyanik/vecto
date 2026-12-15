#include "data_source_ui.hpp"

#include "attribute_help.hpp"
#include "menu_button.hpp"
#include "product_dialog.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/data_url.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph_data.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QLocale>
#include <QtGui/QClipboard>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <memory>

namespace vecto::ui::windows {
namespace {

QMenu& reset_menu(MenuButton& button) {
  auto* menu = button.menu();
  if (!menu) {
    menu = new QMenu(&button);
    button.setMenu(menu);
    button.setPopupMode(QToolButton::InstantPopup);
  }
  menu->clear();
  return *menu;
}

}  // namespace

QString data_text(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString data_source_name(const core::DataSourceIntent& source) {
  return data_text(source.name.empty() ? core::data_source_default_name(source) : source.name);
}

QString data_source_size(const core::DataTableEntry* entry) {
  if (!entry || !entry->table) return entry && !entry->message.empty() ? data_text(entry->message) : QStringLiteral("No data");
  const auto rows = entry->table->row_count();
  const auto columns = entry->table->column_count();
  return QStringLiteral("%1 %2 × %3 %4")
      .arg(rows)
      .arg(rows == 1 ? QStringLiteral("row") : QStringLiteral("rows"))
      .arg(columns)
      .arg(columns == 1 ? QStringLiteral("column") : QStringLiteral("columns"));
}

QString data_source_status(const core::DataTableEntry* entry) {
  if (!entry) return QStringLiteral("Not loaded");
  switch (entry->status) {
    case core::DataSourceStatus::ok: return QStringLiteral("OK");
    case core::DataSourceStatus::warning: return QStringLiteral("Warning");
    case core::DataSourceStatus::error: return QStringLiteral("Error");
    case core::DataSourceStatus::offline: return QStringLiteral("Offline");
    case core::DataSourceStatus::missing: return QStringLiteral("Missing");
  }
  return {};
}

QString data_source_location_note(const core::DataSourceIntent& source) {
  if (source.url.empty()) return {};
  if (source.url.starts_with("http://")) return QStringLiteral("Plain HTTP: the data is not encrypted on the way.");
  if (core::google_published_link(source.url))
    return QStringLiteral("Published-to-web links can lag several minutes behind edits.");
  return {};
}

std::optional<QString> prompt_data_url(QWidget* parent, const QString& heading) {
  QString initial;
  const auto clipboard = QApplication::clipboard()->text().trimmed();
  if (clipboard.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive) ||
      clipboard.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive))
    initial = clipboard;
  TextPromptDialog dialog(parent, heading,
                          QStringLiteral("A CSV, TSV or JSON address, or a Google Sheets link shared as Anyone with the link."),
                          initial, QStringLiteral("Add"));
  dialog.setObjectName(QStringLiteral("dataUrlDialog"));
  auto* field = dialog.field();
  field->setObjectName(QStringLiteral("data.add_url.address"));
  field->setPlaceholderText(QStringLiteral("https://docs.google.com/spreadsheets/d/…"));
  bind_attribute_help(field, field->objectName());
  if (dialog.exec() != QDialog::Accepted) return std::nullopt;
  return dialog.text_value();
}

QString data_records_text(std::string_view path) {
  return path.empty() ? QStringLiteral("Whole document") : data_text(path);
}

QString data_source_load_time(const core::DataTableEntry* entry) {
  if (!entry || entry->loaded_at <= 0) return QStringLiteral("Saved data");
  const auto time = QDateTime::fromSecsSinceEpoch(entry->loaded_at);
  const bool today = time.date() == QDate::currentDate();
  return QStringLiteral("Loaded ") +
      (today ? QLocale().toString(time.time(), QLocale::ShortFormat) : QLocale().toString(time, QLocale::ShortFormat));
}

QString data_source_status_line(const core::DataTableEntry* entry) {
  if (!entry) return QStringLiteral("Not loaded yet.");
  if (!entry->message.empty()) {
    auto text = data_text(entry->message);
    if (entry->status == core::DataSourceStatus::missing && entry->table)
      text += QStringLiteral(" Showing the data saved with the document.");
    else if (entry->status != core::DataSourceStatus::ok && entry->status != core::DataSourceStatus::warning && entry->table)
      text += QStringLiteral(" Showing the last data (") + data_source_load_time(entry).toLower() + QStringLiteral(").");
    return text;
  }
  return data_source_load_time(entry) + QStringLiteral(" · ") + data_source_size(entry);
}

QColor data_source_status_color(const core::DataTableEntry* entry, bool changed_on_disk, const QWidget* widget) {
  QColor color("#6FBF73");
  if (!entry) color = QColor("#8A8F96");
  else if (entry->status == core::DataSourceStatus::missing || entry->status == core::DataSourceStatus::error)
    color = QColor("#E5604F");
  else if (entry->status == core::DataSourceStatus::offline) color = QColor("#8A8F96");
  else if (entry->status == core::DataSourceStatus::warning || changed_on_disk) color = QColor("#E2B350");
  return theme_color(color, widget);
}

QString data_column_label(const core::DataTable& table, std::size_t column) {
  const auto letters = data_text(core::data_column_letters(column));
  if (!table.header() || column >= table.column_count()) return letters;
  return letters + QStringLiteral(" · ") + data_text(table.titles()[column]);
}

std::optional<std::size_t> data_column_position(const core::DataTable& table, const core::GraphDataColumn& column) {
  if (column.title.empty() && column.position < 0) return std::nullopt;
  return core::resolve_data_column(table, column).column;
}

QString data_column_text(const core::DataTable* table, const core::GraphDataColumn& column) {
  if (column.title.empty() && column.position < 0) return QStringLiteral("None");
  if (table)
    if (const auto position = data_column_position(*table, column)) return data_column_label(*table, *position);
  return data_text(column.title.empty() ? core::data_column_letters(static_cast<std::size_t>(std::max(0, column.position)))
                                        : column.title) +
      QStringLiteral(" (not found)");
}

std::array<QString, 3> data_cell_texts(const core::Document& document, const core::DataTableStore& store,
                                       const core::GraphDataCell& cell) {
  const auto* record = document.data.find(cell.source);
  const auto* entry = store.find(cell.source);
  const auto* table = entry && entry->table ? entry->table.get() : nullptr;
  QString source = QStringLiteral("None");
  if (record) source = data_source_name(*record);
  else if (!cell.source.empty()) source = QStringLiteral("Removed source");
  return {source, data_column_text(table, cell.column), data_column_text(table, cell.key_column)};
}

core::GraphDataColumn data_column_of(const core::DataTable& table, std::size_t column) {
  core::GraphDataColumn result;
  if (column < table.column_count()) result.title = std::string(table.titles()[column]);
  result.position = static_cast<std::int32_t>(column);
  return result;
}

void fill_data_column_menu(MenuButton& button, const core::DataTable* table, const core::GraphDataColumn& current,
                           bool none, std::function<void(core::GraphDataColumn)> picked) {
  auto& menu = reset_menu(button);
  button.setText(data_column_text(table, current));
  const auto shared = std::make_shared<std::function<void(core::GraphDataColumn)>>(std::move(picked));
  if (none) {
    auto* action = menu.addAction(QStringLiteral("None"));
    QObject::connect(action, &QAction::triggered, &button, [shared] { (*shared)({}); });
  }
  if (!table) {
    button.setEnabled(false);
    return;
  }
  button.setEnabled(table->column_count() > 0);
  const auto selected = data_column_position(*table, current);
  for (std::size_t column = 0; column < table->column_count(); ++column) {
    auto* action = menu.addAction(data_column_label(*table, column));
    action->setCheckable(true);
    action->setChecked(selected == column);
    QObject::connect(action, &QAction::triggered, &button,
                     [shared, value = data_column_of(*table, column)] { (*shared)(value); });
  }
}

void fill_data_source_menu(MenuButton& button, const core::Document& document, const core::DataTableStore& store,
                           const core::Uuid& current, bool none, std::function<void(core::Uuid)> picked) {
  auto& menu = reset_menu(button);
  const auto shared = std::make_shared<std::function<void(core::Uuid)>>(std::move(picked));
  button.setText(QStringLiteral("None"));
  if (none) {
    auto* action = menu.addAction(QStringLiteral("None"));
    QObject::connect(action, &QAction::triggered, &button, [shared] { (*shared)({}); });
  }
  for (const auto& source : document.data.sources()) {
    const auto name = data_source_name(source);
    auto* action = menu.addAction(name + QStringLiteral("  ·  ") + data_source_size(store.find(source.id)));
    action->setCheckable(true);
    action->setChecked(source.id == current);
    if (source.id == current) button.setText(name);
    QObject::connect(action, &QAction::triggered, &button, [shared, id = source.id] { (*shared)(id); });
  }
  if (!current.empty() && !document.data.find(current)) button.setText(QStringLiteral("Removed source"));
  button.setEnabled(!menu.actions().isEmpty());
}

void fill_choice_menu(MenuButton& button, const QStringList& choices, int current, const QString& shown_suffix,
                      std::function<void(int)> picked) {
  auto& menu = reset_menu(button);
  const auto shared = std::make_shared<std::function<void(int)>>(std::move(picked));
  for (int index = 0; index < choices.size(); ++index) {
    auto* action = menu.addAction(choices[index]);
    action->setCheckable(true);
    action->setChecked(index == current);
    QObject::connect(action, &QAction::triggered, &button, [shared, index] { (*shared)(index); });
  }
  button.setText(current >= 0 && current < choices.size() ? choices[current] + shown_suffix : QString{});
}

}  // namespace vecto::ui::windows
