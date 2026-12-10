// Saved selections (Selection › Save Selection / Load / Delete), stored in the
// document as named selection masks (docs/features/painting-and-animation.md).
#include "vecto/core/editor_core.hpp"
#include "vecto/core/paint_layer_commands.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string_view command, std::string message) {
  return {false, std::string(command) + ": " + std::move(message)};
}

// The saved selection whose id or name is `key`.
std::vector<SavedPixelSelection>::const_iterator find_saved(const std::vector<SavedPixelSelection>& saved,
                                                            std::string_view key) {
  const auto by_id = std::ranges::find_if(saved, [&](const auto& entry) { return entry.id.text() == key; });
  if (by_id != saved.end()) return by_id;
  return std::ranges::find_if(saved, [&](const auto& entry) { return entry.name == key; });
}

std::string trimmed(std::string text) {
  const auto space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  while (!text.empty() && space(static_cast<unsigned char>(text.back()))) text.pop_back();
  std::size_t first = 0;
  while (first < text.size() && space(static_cast<unsigned char>(text[first]))) ++first;
  return text.substr(first);
}
}  // namespace

ActionResult PaintLayerCommands::save_pixel_selection(std::string name) {
  constexpr std::string_view kCommand = "Save Selection";
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure(kCommand, "finish the active edit first");
  const auto& state = editor_.session_.pixel_selection;
  if (!state.active || state.mask.empty()) return failure(kCommand, "nothing is selected");
  name = trimmed(std::move(name));
  if (name.empty()) return failure(kCommand, "enter a name");
  if (name.size() > kMaximumSavedSelectionName) return failure(kCommand, "the name is too long");
  auto saved = editor_.session_.document.saved_pixel_selections();
  const auto existing = std::ranges::find(saved, name, &SavedPixelSelection::name);
  if (existing == saved.end() && saved.size() >= kMaximumSavedPixelSelections)
    return failure(kCommand, "the document holds the most saved selections; delete one first");
  SavedPixelSelection entry{existing == saved.end() ? make_uuid_v7() : existing->id, name, state.mask, state.to_world};
  if (existing == saved.end()) saved.push_back(std::move(entry));
  else if (*existing == entry) return {true, {}};
  else *existing = std::move(entry);
  auto before = editor_.snapshot();
  if (!editor_.session_.document.set_saved_pixel_selections(std::move(saved)))
    return failure(kCommand, "the selection was rejected");
  editor_.push_history(std::string(kCommand), std::move(before));
  return {true, {}};
}

ActionResult PaintLayerCommands::load_saved_pixel_selection(std::string_view key, PixelSelectionCombine combine,
                                                            bool invert) {
  constexpr std::string_view kCommand = "Load Selection";
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure(kCommand, "finish the active edit first");
  const auto& all = editor_.session_.document.saved_pixel_selections();
  const auto found = find_saved(all, key);
  if (found == all.end()) return failure(kCommand, "no saved selection is called \"" + std::string(key) + '"');
  const auto target = pixel_selection_target();
  if (!target) return failure(kCommand, "select one unlocked, visible Paint Layer to hold the selection");
  PixelMask loaded;
  try {
    loaded = project_pixel_mask(found->mask, found->to_world, *target);
    if (invert) {
      loaded = refine_pixel_selection(loaded, PixelSelectionRefine::invert, 0, pixel_selection_domain(*target));
    }
    const auto* active = pixel_selection_for(*target);
    loaded = combine_pixel_selection(active ? *active : PixelMask{}, loaded, combine);
  } catch (const std::exception& error) {
    return failure(kCommand, error.what());
  }
  return set_pixel_selection(*target, std::move(loaded), std::string(kCommand));
}

ActionResult PaintLayerCommands::delete_saved_pixel_selection(std::string_view key) {
  constexpr std::string_view kCommand = "Delete Saved Selection";
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure(kCommand, "finish the active edit first");
  auto saved = editor_.session_.document.saved_pixel_selections();
  const auto found = find_saved(saved, key);
  if (found == saved.end()) return failure(kCommand, "no saved selection is called \"" + std::string(key) + '"');
  saved.erase(found);
  auto before = editor_.snapshot();
  if (!editor_.session_.document.set_saved_pixel_selections(std::move(saved)))
    return failure(kCommand, "the change was rejected");
  editor_.push_history(std::string(kCommand), std::move(before));
  return {true, {}};
}

}  // namespace vecto::core
