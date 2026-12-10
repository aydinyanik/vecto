// The artboard grid (artboard_grid.hpp): artboards lie in grid cells in list order.
#include "vecto/core/artboard_grid.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace vecto::core {
namespace {

using ColumnWidths = std::array<double, std::size_t(kMaximumArtboardColumns)>;

std::size_t clamped_columns(std::int32_t columns) noexcept {
  return std::size_t(std::clamp(columns, std::int32_t{1}, kMaximumArtboardColumns));
}

// Calls `place(index, position)` for each of `count` cells read through `cell(index)`.
template <class Cell, class Place>
void lay_out(std::size_t count, std::int32_t requested, Point origin, Cell cell, Place place) noexcept {
  const auto columns = clamped_columns(requested);
  ColumnWidths widths{};
  for (std::size_t i = 0; i < count; ++i) widths[i % columns] = std::max(widths[i % columns], cell(i).width);
  double y = origin.y;
  for (std::size_t row_start = 0; row_start < count; row_start += columns) {
    double x = origin.x;
    double row_height = 0;
    for (std::size_t i = row_start; i < std::min(count, row_start + columns); ++i) {
      place(i, Point{x, y});
      x += widths[i % columns] + kArtboardGridGap;
      row_height = std::max(row_height, cell(i).height);
    }
    y += row_height + kArtboardGridGap;
  }
}

}  // namespace

std::vector<Point> artboard_grid_positions(const std::vector<ArtboardGridCell>& cells, std::int32_t columns,
                                           Point origin) {
  std::vector<Point> positions(cells.size());
  lay_out(cells.size(), columns, origin, [&](std::size_t i) { return cells[i]; },
          [&](std::size_t i, Point at) { positions[i] = at; });
  return positions;
}

void Document::arrange_artboards() noexcept {
  const auto& boards = std::as_const(artboards_);
  if (boards.empty()) return;
  const Point origin = boards.front().transform.position;
  bool moved = false;
  lay_out(boards.size(), artboard_columns_, origin,
      [&](std::size_t i) { return ArtboardGridCell{boards[i].width, boards[i].height}; },
      [&](std::size_t i, Point at) {
        const auto& current = boards[i].transform.position;
        if (current.x == at.x && current.y == at.y) return;
        auto& board = artboards_.write()[i];
        const Point delta{at.x - board.transform.position.x, at.y - board.transform.position.y};
        board.transform.position = at;
        if (board.transform.affine) {
          (*board.transform.affine)[4] += delta.x;
          (*board.transform.affine)[5] += delta.y;
        }
        moved = true;
      });
  if (moved) mark_changed({}, true);
}

bool Document::set_artboard_columns(std::int32_t columns) noexcept {
  if (columns < 1 || columns > kMaximumArtboardColumns || columns == artboard_columns_) return false;
  artboard_columns_ = columns;
  arrange_artboards();
  mark_changed({}, true);
  return true;
}

}  // namespace vecto::core
