#pragma once

#include "vecto/core/swatch.hpp"

#include <QtCore/QPoint>
#include <QtCore/QString>
#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <vector>

class QMimeData;
class QPainterPath;

namespace vecto::ui::windows {

// One chip of the Swatches panel: a document swatch, a Recent color or a
// derived Document Color. Presentation data only; the document owns intent.
// A resource chip (a library entry such as a Lens Flare element kind) shows its
// thumbnail and drags the payload its grid's `drag` callback makes.
struct SwatchChip final {
  enum class Source { swatch, recent, document, material, resource };
  Source source{Source::swatch};
  core::Uuid id;
  core::Color color;
  QString name;
  core::SwatchType type{core::SwatchType::global};
  bool animated{}, out_of_gamut{}, selected{};
  std::size_t uses{};
  std::vector<core::GradientStop> stops;  // SWATCH-002 gradient swatch (current frame).
  QImage thumbnail; // Disposable preview, never document intent.
  // Tile layout (setTileColumns): a second line under the name (tags) and, when set,
  // a favourite star on the thumbnail (filled when true).
  QString detail;
  std::optional<bool> starred;
  friend bool operator==(const SwatchChip&, const SwatchChip&) = default;
};

// Shared chip selection semantics for resource panels.
void select_resource_chip(std::vector<core::Uuid>& selected, const core::Uuid&, Qt::KeyboardModifiers);

// Custom-painted grid/list of chips with hover, click, drag and drop.
class SwatchChipGrid final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(int)> hovered;  // -1 when the pointer leaves every chip.
    std::function<void(int, Qt::KeyboardModifiers)> clicked;
    std::function<void(int)> activated;
    std::function<void(int, QPoint)> context;
    // A swatch dropped onto this grid: `replace` targets chip `index`,
    // otherwise `index` is the insertion position among this grid's chips.
    std::function<void(const core::Uuid&, int, bool)> dropped;
    // Resource chips: the drag payload of chip `index`, and the help ID their hover shows
    // (material chips too: empty shows the document Material help).
    std::function<QMimeData*(int)> drag;
    QString help;
    // Tile layout: the star of chip `index` was clicked (instead of the chip).
    std::function<void(int)> starred;
  };
  SwatchChipGrid(Callbacks callbacks, bool accepts_swatches, QWidget* parent = nullptr);
  void setChips(std::vector<SwatchChip> chips, bool list, bool large);
  [[nodiscard]] const std::vector<SwatchChip>& chips() const noexcept { return chips_; }
  [[nodiscard]] int indexAt(QPoint point) const;
  // Hover highlight without the hovered callback (rail flyout sampling).
  void highlight(int index) { if (index != hovered_) { hovered_ = index; update(); } }
  void setThumbnail(int index, const QImage& image);
  // Preset gallery tiles: up to `columns` columns of 16:9 thumbnails, each with its
  // name and detail line below (0 restores the chip layout). Narrow widths use fewer
  // columns.
  void setTileColumns(int columns);
  // Palette layout for the chip grid: chips touch edge to edge with no outline, the
  // cells stretch to fill the row, and only the palette's outer corners are rounded.
  void setFlush(bool flush);
  [[nodiscard]] QRect chipRect(int index) const;
  [[nodiscard]] bool hasHeightForWidth() const override { return true; }
  [[nodiscard]] int heightForWidth(int width) const override;
  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  [[nodiscard]] int chipSize() const noexcept { return large_ ? 40 : 25; }
  [[nodiscard]] bool flushGrid() const noexcept { return flush_ && !list_ && tile_columns_ == 0; }
  [[nodiscard]] int spacing() const noexcept;
  [[nodiscard]] int margin() const noexcept;
  // Flush layout: the square cell size at `width`.
  [[nodiscard]] int flushCell(int width) const;
  // The chip's outline: rounded per chip, or only on the palette's outer corners when flush.
  [[nodiscard]] QPainterPath chipPath(int index, QRect swatch) const;
  [[nodiscard]] int tileWidth(int width) const;
  [[nodiscard]] int tileTextHeight() const;
  [[nodiscard]] QRect starRect(int index) const;
  void paintTile(QPainter& painter, QRect rect, const SwatchChip& chip, bool hovered) const;
  [[nodiscard]] int columns(int width) const;
  [[nodiscard]] int rowHeight() const;
  // Drop target at `point`: {index, replace}.
  [[nodiscard]] std::pair<int, bool> dropTarget(QPoint point) const;
  void setHovered(int index);
  void paintChip(QPainter& painter, QRect rect, const SwatchChip& chip, int index) const;
  Callbacks callbacks_;
  std::vector<SwatchChip> chips_;
  bool accepts_swatches_{};
  bool list_{};
  bool large_{};
  int tile_columns_{};
  bool flush_{};
  int hovered_{-1};
  int pressed_{-1};
  QPoint press_position_;
  int drop_index_{-1};
  bool drop_replace_{};
};

}  // namespace vecto::ui::windows
