#include "data_cell_fields.hpp"

#include "attribute_help.hpp"
#include "data_source_ui.hpp"
#include "menu_button.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>

#include <array>
#include <utility>

namespace vecto::ui::windows {
namespace {

MenuButton* cell_menu(const char* name, const QString& accessible, QWidget* parent) {
  auto* button = new MenuButton(parent);
  button->setObjectName(QString::fromUtf8(name));
  button->setAccessibleName(accessible);
  button->setFocusPolicy(Qt::StrongFocus);
  button->setMinimumHeight(30);
  bind_attribute_help(button, button->objectName());
  return button;
}

}  // namespace

DataCellFields::DataCellFields(core::EditorServices& editor, QWidget* parent) : QWidget(parent), editor_(editor) {
  // A container on node cards: transparent, only the dropdown faces paint (node-card rule).
  setObjectName(QStringLiteral("dataCellFields"));
  setAttribute(Qt::WA_TranslucentBackground);
  setStyleSheet(QStringLiteral("#dataCellFields,#dataCellFields QLabel{background:transparent;}"));
  auto* grid = new QGridLayout(this);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setHorizontalSpacing(6);
  grid->setVerticalSpacing(6);
  source_ = cell_menu("data.node.source", QStringLiteral("Data Source"), this);
  column_ = cell_menu("data.node.column", QStringLiteral("Column"), this);
  key_column_ = cell_menu("data.node.key_column", QStringLiteral("Key Column"), this);
  const std::array<std::pair<QString, MenuButton*>, 3> rows{
      std::pair{QStringLiteral("Source"), source_}, std::pair{QStringLiteral("Column"), column_},
      std::pair{QStringLiteral("Key Column"), key_column_}};
  for (int index = 0; index < 3; ++index) {
    auto* label = new QLabel(rows[std::size_t(index)].first, this);
    label->setMinimumWidth(64);
    grid->addWidget(label, index, 0);
    grid->addWidget(rows[std::size_t(index)].second, index, 1);
  }
  grid->setColumnStretch(1, 1);
}

void DataCellFields::refresh(const core::GraphDataCell& cell) {
  cell_ = cell;
  const auto& document = editor_.session.displayed_document();
  const auto& store = editor_.data_sources.store();
  const auto* entry = store.find(cell.source);
  const auto* table = entry && entry->table ? entry->table.get() : nullptr;
  // Picks apply after the menu closes: the edit can rebuild the card holding these fields.
  const auto apply = [this](core::GraphDataCell next) {
    QTimer::singleShot(0, this, [this, next] {
      if (changed) changed(next);
    });
  };
  fill_data_source_menu(*source_, document, store, cell.source, true, [this, apply](core::Uuid source) {
    auto next = cell_;
    if (next.source == source) return;
    next.source = source;
    apply(next);
  });
  fill_data_column_menu(*column_, table, cell.column, true, [this, apply](core::GraphDataColumn column) {
    auto next = cell_;
    next.column = std::move(column);
    apply(next);
  });
  fill_data_column_menu(*key_column_, table, cell.key_column, true, [this, apply](core::GraphDataColumn column) {
    auto next = cell_;
    next.key_column = std::move(column);
    apply(next);
  });
}

}  // namespace vecto::ui::windows
