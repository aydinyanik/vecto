#pragma once
#include "mixed_value_widgets.hpp"
#include "vecto/core/neighborhood_filter.hpp"
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QPushButton>

namespace vecto::ui::windows {
// The spatial surface is compact even at 9×9. Numeric interaction is delegated
// to the shared ScrubbableDoubleSpinBox via addScrubSurface(), not reimplemented.
class NeighborhoodMatrixCell final : public QPushButton {
 public:
  NeighborhoodMatrixCell(std::size_t index, QWidget* parent);
  QSize sizeHint() const override;
  bool selected{}, mask{}, mixed{}, enabled_sample{true};
  double weight{};
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  std::size_t index_;
};

class NeighborhoodMatrix final : public QWidget {
 public:
  explicit NeighborhoodMatrix(QWidget* parent);
  void setSize(core::NeighborhoodSize size);
  std::optional<std::size_t> cellAt(QPoint global) const;
  std::array<NeighborhoodMatrixCell*, core::kNeighborhoodCells> cells;
 private:
  QGridLayout* grid_;
  std::optional<core::NeighborhoodSize> size_;
};
}  // namespace vecto::ui::windows
