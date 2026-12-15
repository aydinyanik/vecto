#include "data_table_view.hpp"

#include "vecto/core/data_table.hpp"

#include <QtCore/QAbstractTableModel>
#include <QtWidgets/QHeaderView>

#include <algorithm>
#include <limits>

namespace vecto::ui::windows {
namespace {

// Long cells are shortened in the grid; the tooltip shows more of them.
constexpr qsizetype kShownCellCharacters = 160;
constexpr qsizetype kTooltipCellCharacters = 2000;

QString cell_text(std::string_view text, qsizetype limit) {
  const auto bytes = std::min<std::size_t>(text.size(), std::size_t(limit) * 4);
  auto value = QString::fromUtf8(text.data(), static_cast<qsizetype>(bytes));
  value.replace(QLatin1Char('\n'), QChar(0x21B5));
  if (value.size() > limit || bytes < text.size()) value = value.left(limit) + QChar(0x2026);
  return value;
}

}  // namespace

class DataTableModel final : public QAbstractTableModel {
 public:
  using QAbstractTableModel::QAbstractTableModel;

  void setTable(std::shared_ptr<const core::DataTable> table) {
    beginResetModel();
    table_ = std::move(table);
    endResetModel();
  }
  [[nodiscard]] const std::shared_ptr<const core::DataTable>& table() const noexcept { return table_; }

  int rowCount(const QModelIndex& parent = {}) const override {
    if (parent.isValid() || !table_) return 0;
    return static_cast<int>(std::min<std::size_t>(table_->row_count(), std::numeric_limits<int>::max()));
  }
  int columnCount(const QModelIndex& parent = {}) const override {
    if (parent.isValid() || !table_) return 0;
    return static_cast<int>(std::min<std::size_t>(table_->column_count(), std::numeric_limits<int>::max()));
  }
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
    if (!table_ || section < 0 || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) return {};
    if (orientation == Qt::Vertical) {
      if (role == Qt::ToolTipRole) return QStringLiteral("Row Index %1").arg(section);
      return section;
    }
    const auto column = static_cast<std::size_t>(section);
    if (column >= table_->column_count()) return {};
    const auto letters = QString::fromStdString(core::data_column_letters(column));
    if (!table_->header()) return letters;
    const auto title = table_->titles()[column];
    const auto text = cell_text(title, role == Qt::ToolTipRole ? kTooltipCellCharacters : 40);
    return role == Qt::ToolTipRole ? QStringLiteral("Column %1: %2").arg(letters, text) : letters + QLatin1Char('\n') + text;
  }
  QVariant data(const QModelIndex& index, int role) const override {
    if (!table_ || !index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) return {};
    const auto row = static_cast<std::size_t>(index.row());
    const auto column = static_cast<std::size_t>(index.column());
    if (!table_->has_cell(row, column)) return {};
    const auto text = table_->cell(row, column);
    if (role == Qt::ToolTipRole) return text.size() > std::size_t(kShownCellCharacters) ? cell_text(text, kTooltipCellCharacters) : QVariant{};
    return cell_text(text, kShownCellCharacters);
  }

 private:
  std::shared_ptr<const core::DataTable> table_;
};

DataTableView::DataTableView(QWidget* parent) : QTableView(parent) {
  setObjectName(QStringLiteral("dataSourceTable"));
  setAccessibleName(QStringLiteral("Data Source table"));
  setAlternatingRowColors(true);
  setEditTriggers(QAbstractItemView::NoEditTriggers);
  setSelectionBehavior(QAbstractItemView::SelectItems);
  setSelectionMode(QAbstractItemView::SingleSelection);
  setWordWrap(false);
  verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  verticalHeader()->setDefaultSectionSize(24);
  horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  horizontalHeader()->setDefaultSectionSize(120);
  horizontalHeader()->setSectionsClickable(true);
  horizontalHeader()->setHighlightSections(true);
  model_ = new DataTableModel(this);
  setModel(model_);
  connect(this, &QTableView::clicked, this, [this](const QModelIndex& index) {
    if (index.isValid() && cellClicked)
      cellClicked(static_cast<std::size_t>(index.row()), static_cast<std::size_t>(index.column()));
  });
  connect(horizontalHeader(), &QHeaderView::sectionClicked, this, [this](int section) {
    if (section >= 0 && columnClicked) columnClicked(static_cast<std::size_t>(section));
  });
}

void DataTableView::setTable(std::shared_ptr<const core::DataTable> table) {
  if (table == model_->table()) return;
  const auto row = currentIndex().row();
  const auto column = currentIndex().column();
  model_->setTable(std::move(table));
  if (row >= 0 && column >= 0 && row < model_->rowCount() && column < model_->columnCount())
    setCurrentIndex(model_->index(row, column));
}

const std::shared_ptr<const core::DataTable>& DataTableView::table() const noexcept { return model_->table(); }

void DataTableView::showCell(std::optional<std::size_t> column, std::optional<std::size_t> row) {
  if (!column || *column >= static_cast<std::size_t>(model_->columnCount())) {
    clearSelection();
    return;
  }
  const auto rows = model_->rowCount();
  if (rows <= 0) return;
  const int at_row = row ? static_cast<int>(std::min<std::size_t>(*row, std::size_t(rows - 1))) : 0;
  const auto index = model_->index(at_row, static_cast<int>(*column));
  if (index == currentIndex()) return;
  setCurrentIndex(index);
  scrollTo(index, QAbstractItemView::EnsureVisible);
}

}  // namespace vecto::ui::windows
