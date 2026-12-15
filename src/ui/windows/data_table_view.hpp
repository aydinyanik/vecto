#pragma once
// The table grid of a Data Source (docs/features/data-sources.md 5, 8.2): a read-only model
// over a parsed DataTable in a QTableView set up like the node graph attribute table. The
// column-title row is the pinned header (letters, then titles), rows are numbered from 0 (the
// Row Index values), and fixed row heights mean only the visible rows are built.
#include <QtWidgets/QTableView>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>

namespace vecto::core {
class DataTable;
}

namespace vecto::ui::windows {
class DataTableModel;

class DataTableView final : public QTableView {
 public:
  explicit DataTableView(QWidget* parent = nullptr);
  void setTable(std::shared_ptr<const core::DataTable> table);
  [[nodiscard]] const std::shared_ptr<const core::DataTable>& table() const noexcept;
  // Shows the linked cell (or column) as the current cell and scrolls to it.
  void showCell(std::optional<std::size_t> column, std::optional<std::size_t> row);
  // A click on a cell (row, column) or on a column title.
  std::function<void(std::size_t row, std::size_t column)> cellClicked;
  std::function<void(std::size_t column)> columnClicked;

 private:
  DataTableModel* model_{};
};

}  // namespace vecto::ui::windows
