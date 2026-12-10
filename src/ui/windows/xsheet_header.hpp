#pragma once
#include "xsheet_layout.hpp"

#include <QtGui/QColor>
#include <optional>
#include <utility>
#include <vector>

class QPainter;

namespace vecto::ui::windows {
class DrawingThumbnails;

// A header drag that reorders a Drawing Layer among its siblings.
struct XsheetColumnDrag {
  core::Uuid layer;
  double press_x{};
  bool started{};
  std::optional<core::Uuid> target;
  // Follows the pointer at `x` over `column`; false until the drag starts. Only
  // siblings become targets, so the drop line shows only where a drop works.
  bool follow(double x, const XsheetColumn* column, const core::Document& document);
};

struct XsheetHeaderPaint {
  const std::vector<XsheetColumn>& columns;
  double left{};  // viewport x of column position 0
  int title{}, height{};
  QColor header, text;
  // A header drag's dragged layer and the sibling it would land beside.
  std::optional<std::pair<core::Uuid, core::Uuid>> drop;
};

// Column names on their label-color bands, each Drawing Layer's first drawing
// under its name, and a header drag's drop line.
void paint_xsheet_header(QPainter& painter, const XsheetHeaderPaint& header, const core::Document& document,
                         DrawingThumbnails& thumbnails, qreal device_pixel_ratio);

}  // namespace vecto::ui::windows
