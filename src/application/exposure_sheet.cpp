#include "vecto/application/exposure_sheet.hpp"

#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editorial_intent.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <sstream>

namespace vecto::application {
namespace {

std::string label(const core::Document& document, const core::GroupIntent& layer, const core::Uuid& drawing) {
  std::string name(document.name_of(drawing));
  if (name.starts_with("Drawing ") && name.size() > 8 &&
      std::ranges::all_of(name.substr(8), [](unsigned char c) { return c >= '0' && c <= '9'; }))
    return name.substr(8);
  if (!name.empty()) return name;
  const auto at = std::ranges::find(layer.children, drawing);
  return std::to_string(at - layer.children.begin() + 1);
}

std::string quoted(const std::string& text) {
  if (text.find_first_of(",\"\n\r") == std::string::npos) return text;
  std::string result = "\"";
  for (const char c : text) result += c == '"' ? std::string("\"\"") : std::string(1, c);
  return result + '"';
}

std::string json(const std::string& text) {
  std::string result = "\"";
  for (const unsigned char c : text) {
    if (c == '"' || c == '\\') { result += '\\'; result += char(c); }
    else if (c < 0x20) { char buffer[8]; std::snprintf(buffer, sizeof buffer, "\\u%04x", c); result += buffer; }
    else result += char(c);
  }
  return result + '"';
}

}  // namespace

ExposureSheet exposure_sheet(const core::Document& document, const core::Uuid& board_id, std::string name) {
  ExposureSheet sheet;
  const auto* board = document.find_artboard(board_id);
  if (!board) return sheet;
  sheet.document = name.empty() ? std::string("Untitled") : std::move(name);
  sheet.board = board->name;
  sheet.fps = board->timeline.fps;
  sheet.first = board->timeline.playback_start;
  sheet.last = std::max(board->timeline.playback_start, board->timeline.playback_end);
  const auto rows = std::size_t(sheet.last - sheet.first + 1);
  const std::function<void(const core::Uuid&)> visit = [&](const core::Uuid& id) {
    const auto* group = document.find_group(id);
    if (group && group->drawing_sheet) {
      ExposureSheet::Column column{group->name, id, std::vector<std::string>(rows)};
      core::Uuid previous;
      bool started = false;
      // The exposures as they play, clips included.
      const auto shown = *core::drawing_sheet_for_edit(document, id);
      for (std::size_t row = 0; row < rows; ++row) {
        const auto drawing = core::exposed_drawing(shown, double(sheet.first + std::int32_t(row)));
        if (!started || drawing != previous) column.cells[row] = drawing.empty() ? (started && !previous.empty() ? "X" : "") : label(document, *group, drawing);
        previous = drawing;
        started = true;
      }
      sheet.columns.push_back(std::move(column));
      return;  // drawings are not layers
    }
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) visit(child);
  };
  for (const auto& child : board->children) visit(child);
  sheet.notes.assign(rows, {});
  for (const auto& marker : board->markers) {
    const auto frame = core::editorial_frame(marker.start, sheet.fps);
    if (frame >= sheet.first && frame <= sheet.last && !marker.name.empty()) {
      auto& note = sheet.notes[std::size_t(frame - sheet.first)];
      note += (note.empty() ? "" : " / ") + marker.name;
    }
  }
  return sheet;
}

std::string exposure_sheet_csv(const ExposureSheet& sheet) {
  std::ostringstream out;
  out << "Frame";
  for (const auto& column : sheet.columns) out << ',' << quoted(column.name);
  out << ",Notes\r\n";
  for (std::size_t row = 0; row < sheet.notes.size(); ++row) {
    out << sheet.first + std::int32_t(row);
    for (const auto& column : sheet.columns) out << ',' << quoted(column.cells[row]);
    out << ',' << quoted(sheet.notes[row]) << "\r\n";
  }
  return out.str();
}

std::string exposure_sheet_xdts(const ExposureSheet& sheet) {
  std::ostringstream out;
  const auto duration = sheet.notes.size();
  out << "exchangeDigitalTimeSheet Save Data\n{\"header\":{\"cut\":\"1\",\"scene\":\"1\"},\"timeTables\":[{\"duration\":" << duration
      << ",\"name\":" << json(sheet.board) << ",\"timeTableHeaders\":[{\"fieldId\":0,\"names\":[";
  for (std::size_t i = 0; i < sheet.columns.size(); ++i) out << (i ? "," : "") << json(sheet.columns[i].name);
  out << "]}],\"fields\":[{\"fieldId\":0,\"tracks\":[";
  for (std::size_t track = 0; track < sheet.columns.size(); ++track) {
    out << (track ? "," : "") << "{\"trackNo\":" << track << ",\"frames\":[";
    bool first = true;
    const auto cell = [&](std::size_t frame, const std::string& value) {
      out << (first ? "" : ",") << "{\"frame\":" << frame << ",\"data\":[{\"id\":0,\"values\":[" << json(value) << "]}]}";
      first = false;
    };
    const auto& cells = sheet.columns[track].cells;
    for (std::size_t row = 0; row < cells.size(); ++row)
      if (!cells[row].empty()) cell(row, cells[row] == "X" ? "SYMBOL_NULL_CELL" : cells[row]);
    cell(duration, "SYMBOL_NULL_CELL");
    out << "]}";
  }
  out << "]}]}],\"version\":5}\n";
  return out.str();
}

}  // namespace vecto::application
