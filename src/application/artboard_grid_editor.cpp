// The artboard grid commands (artboard_grid.hpp): the column count, and moving artboards
// to another grid position.
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_core.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
}  // namespace

ActionResult ArtboardCommands::set_artboard_columns(std::int32_t columns) {
  if (!editor_.session_.document_open || editor_.session_.transaction)
    return failure("Finish the current edit before changing the artboard grid");
  if (columns < 1 || columns > kMaximumArtboardColumns) return failure("The artboard grid has 1 to 64 columns");
  if (columns == editor_.session_.document.artboard_columns()) return {true, {}};
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.set_artboard_columns(columns)) return failure("The artboard grid was not changed");
  editor_.evaluate();
  editor_.push_history("Change Artboard Columns", before);
  return {true, {}};
}

ActionResult ArtboardCommands::move_artboards(const std::vector<Uuid>& ids, std::size_t index) {
  if (!editor_.session_.document_open || editor_.session_.transaction)
    return failure("Finish the current edit before moving artboards");
  const auto& boards = editor_.session_.document.artboards();
  if (ids.empty()) return failure("Choose the artboards to move");
  std::vector<Uuid> moved;
  std::vector<Uuid> rest;
  for (const auto& board : boards) {
    if (std::ranges::find(ids, board.id) != ids.end()) moved.push_back(board.id);
    else rest.push_back(board.id);
  }
  if (moved.size() != ids.size()) return failure("Choose existing artboards, each once");
  // The moved artboards keep their list order and go in at `index` of the result.
  auto order = rest;
  order.insert(order.begin() + std::ptrdiff_t(std::min(index, rest.size())), moved.begin(), moved.end());
  if (std::ranges::equal(order, boards, {}, {}, &ArtboardIntent::id)) return {true, {}};
  const auto before = editor_.snapshot();
  auto candidate = editor_.session_.document;
  for (std::size_t position = 0; position < order.size(); ++position) {
    const auto& current = candidate.artboards();
    if (current[position].id == order[position]) continue;
    if (!candidate.reorder_artboard(order[position], position)) return failure("The artboards could not be moved");
  }
  editor_.session_.document = std::move(candidate);
  const auto& now = editor_.session_.document.artboards();
  const auto active = std::ranges::find(now, editor_.session_.active_artboard_id, &ArtboardIntent::id);
  if (active != now.end()) editor_.session_.active_artboard_index_hint = std::size_t(active - now.begin());
  editor_.evaluate();
  editor_.push_history(moved.size() == 1 ? "Move Artboard" : "Move Artboards", before);
  return {true, {}};
}

}  // namespace vecto::core
