// Timing takes of Drawing Layers (docs/features/painting-and-animation.md Stage 12b).
#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

DrawingSheetIntent* sheet_of(Document& document, const Uuid& layer) {
  auto* group = document.mutable_find<GroupIntent>(layer);
  return group && group->drawing_sheet ? &*group->drawing_sheet : nullptr;
}

// Puts the timing in use back into its take so another can take its place.
void stash(DrawingSheetIntent& sheet) {
  if (sheet.takes.empty()) sheet.takes.push_back({"Take 1", {}});
  sheet.takes[sheet.active_take].exposures = sheet.exposures;
}

void use(DrawingSheetIntent& sheet, std::size_t index) {
  sheet.active_take = std::uint32_t(index);
  sheet.exposures = std::exchange(sheet.takes[index].exposures, {});
}

bool valid_name(const DrawingSheetIntent& sheet, const std::string& name, std::size_t except) {
  if (name.empty() || name.size() > kMaximumTakeName) return false;
  for (std::size_t i = 0; i < sheet.takes.size(); ++i)
    if (i != except && sheet.takes[i].name == name) return false;
  return true;
}

}  // namespace

ActionResult DrawingLayerCommands::new_drawing_take(std::string name) {
  return edit_drawing_layers("New Take", [&](Document& candidate, const Uuid& layer) -> std::string {
    auto& sheet = *sheet_of(candidate, layer);
    if (sheet.takes.size() >= kMaximumDrawingTakes) return "A Drawing Layer holds at most 32 takes";
    const auto timing = sheet.exposures;
    stash(sheet);
    auto label = name;
    for (std::size_t n = sheet.takes.size() + 1; label.empty() || !valid_name(sheet, label, sheet.takes.size()); ++n) {
      if (!name.empty()) return "Each take needs its own name";
      label = "Take " + std::to_string(n);
    }
    sheet.takes.push_back({label, timing});
    use(sheet, sheet.takes.size() - 1);
    return {};
  });
}

ActionResult DrawingLayerCommands::switch_drawing_take(const std::string& name) {
  return edit_drawing_layers("Switch Take", [&](Document& candidate, const Uuid& layer) -> std::string {
    auto& sheet = *sheet_of(candidate, layer);
    const auto found = std::ranges::find(sheet.takes, name, &DrawingTake::name);
    if (found == sheet.takes.end()) return "The Drawing Layer has no take named " + name;
    const auto index = std::size_t(found - sheet.takes.begin());
    if (index == sheet.active_take) return {};
    stash(sheet);
    use(sheet, index);
    return {};
  });
}

ActionResult DrawingLayerCommands::rename_drawing_take(std::string name) {
  return edit_drawing_layers("Rename Take", [&](Document& candidate, const Uuid& layer) -> std::string {
    auto& sheet = *sheet_of(candidate, layer);
    if (sheet.takes.empty()) return "Add a take before naming it";
    if (!valid_name(sheet, name, sheet.active_take)) return "Each take needs its own name of 1 to 64 characters";
    sheet.takes[sheet.active_take].name = name;
    return {};
  });
}

ActionResult DrawingLayerCommands::delete_drawing_take() {
  return edit_drawing_layers("Delete Take", [&](Document& candidate, const Uuid& layer) -> std::string {
    auto& sheet = *sheet_of(candidate, layer);
    if (sheet.takes.size() < 2) return "The Drawing Layer has only one take";
    const auto removed = sheet.active_take;
    use(sheet, removed == 0 ? 1 : removed - 1);
    sheet.takes.erase(sheet.takes.begin() + std::ptrdiff_t(removed));
    if (sheet.active_take > removed) --sheet.active_take;
    if (sheet.takes.size() == 1) { sheet.takes.clear(); sheet.active_take = 0; }
    return {};
  });
}

std::pair<std::vector<std::string>, std::string> DrawingLayerCommands::drawing_takes(const Uuid& layer) const {
  std::pair<std::vector<std::string>, std::string> result;
  const auto* group = editor_.session_.document.find_group(layer);
  if (!group || !group->drawing_sheet || group->drawing_sheet->takes.empty()) return result;
  for (const auto& take : group->drawing_sheet->takes) result.first.push_back(take.name);
  result.second = group->drawing_sheet->takes[group->drawing_sheet->active_take].name;
  return result;
}

}  // namespace vecto::core
