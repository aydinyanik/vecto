#pragma once
// Exposure sheet handoff (docs/features/painting-and-animation.md Stage 12d): the
// active artboard's Drawing Layer timing as a table, written as CSV or XDTS.
#include "vecto/core/document.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vecto::application {

// One column per Drawing Layer of the board (hierarchy order) and one row per frame of
// its playback range. A cell holds the drawing's label where the exposed drawing
// changes, "X" where a blank or gap follows a drawing, and stays empty through holds.
// Labels are drawing names, shortened to the number for "Drawing N".
struct ExposureSheet final {
  std::string document, board;
  double fps{24};
  std::int32_t first{}, last{};
  struct Column final {
    std::string name;
    core::Uuid layer;
    std::vector<std::string> cells;
  };
  std::vector<Column> columns;
  std::vector<std::string> notes;  // the board's markers by frame
};
// `name` is the document's name for the sheet's heading.
[[nodiscard]] ExposureSheet exposure_sheet(const core::Document&, const core::Uuid& board, std::string name = {});
// Frame, one column per layer, then Notes; RFC 4180 quoting.
[[nodiscard]] std::string exposure_sheet_csv(const ExposureSheet&);
// The XDTS exchange timesheet: its header line, then the JSON with cell tracks (frames
// from 0 at the first sheet frame; blanks as SYMBOL_NULL_CELL). Interchange only;
// round trips with other applications are not qualified.
[[nodiscard]] std::string exposure_sheet_xdts(const ExposureSheet&);

}  // namespace vecto::application
