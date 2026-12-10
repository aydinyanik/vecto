#include "vecto/core/editor_core.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

ActionResult replace_markers(EditorCore& editor, std::vector<EditorialMarker> markers, std::string label) {
  auto& document = editor.session_.document;
  const auto* found = document.find_artboard(editor.session_.active_artboard_id);
  if (!found) return failure("No active artboard");
  if (!valid_editorial_markers(markers)) return failure("Invalid marker");
  if (found->markers == markers) return {true, {}};
  auto board = *found;
  std::ranges::stable_sort(markers, {}, [](const EditorialMarker& m) { return m.start.seconds(); });
  board.markers = std::move(markers);
  return editor.structural_action(std::move(label), [&] { return document.replace_artboard(std::move(board)); });
}
}  // namespace

ActionResult TimelineCommands::set_marker(EditorialMarker marker) {
  if (editor_.session_.transaction) return failure("Finish the active edit first");
  const auto* board = editor_.session_.document.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return failure("No active artboard");
  auto markers = board->markers;
  const auto found = std::ranges::find(markers, marker.id, &EditorialMarker::id);
  const bool added = found == markers.end();
  if (added) markers.push_back(std::move(marker));
  else *found = std::move(marker);
  return replace_markers(editor_, std::move(markers), added ? "Add Marker" : "Edit Marker");
}

ActionResult TimelineCommands::delete_marker(const Uuid& marker) {
  if (editor_.session_.transaction) return failure("Finish the active edit first");
  const auto* board = editor_.session_.document.find_artboard(editor_.session_.active_artboard_id);
  if (!board) return failure("No active artboard");
  auto markers = board->markers;
  if (!std::erase_if(markers, [&](const EditorialMarker& m) { return m.id == marker; })) return failure("No such marker");
  return replace_markers(editor_, std::move(markers), "Delete Marker");
}

ActionResult TimelineCommands::step_to_marker(std::int32_t direction) {
  const auto* board = editor_.session_.document.find_artboard(editor_.session_.active_artboard_id);
  if (!board || direction == 0) return failure("No marker");
  const auto& timeline = active_timeline();
  const auto current = current_frame();
  std::optional<std::int32_t> destination;
  for (const auto& m : board->markers) {
    const auto frame = editorial_frame(m.start, timeline.fps);
    if (frame < timeline.playback_start || frame > timeline.playback_end || (direction < 0 ? frame >= current : frame <= current)) continue;
    if (!destination || (direction < 0 ? frame > *destination : frame < *destination)) destination = frame;
  }
  if (!destination) return failure(direction < 0 ? "No previous marker" : "No next marker");
  return set_current_frame(*destination);
}
}  // namespace vecto::core
