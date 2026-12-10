// Drawing assets: cycles, mouth sets and drawings from the library
// (docs/features/painting-and-animation.md Stage 12c).
#include "vecto/core/editor_core.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
}  // namespace

ActionResult DrawingLayerCommands::insert_library_drawings(const Document& source, const std::vector<Uuid>& roots,
                                                           const std::string& asset, std::int32_t repeat, bool linked) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before inserting drawings");
  if (repeat < 1 || repeat > 1000) return failure("Repeat a cycle 1 to 1000 times");
  if (asset.empty() || asset.size() > kMaximumAssetId) return failure("The library asset has no identity");
  const auto* origin = roots.empty() ? nullptr : source.find_group(roots.front());
  if (!origin || !origin->drawing_sheet || origin->children.empty()) return failure("The asset holds no drawings");
  const auto layers = selected_drawing_layers();
  if (layers.size() != 1) return failure("Select one Drawing Layer to insert the drawings into");
  const auto layer = layers.front();
  auto candidate = editor_.session_.document;
  if (candidate.effective_lock(layer, LockScope::hierarchy) || candidate.effective_lock(layer, LockScope::full_branch))
    return failure("The Drawing Layer is locked");
  const auto* board = candidate.owning_artboard(layer);
  if (!board) return failure("The Drawing Layer is unavailable");
  const auto artboard = board->id;
  // Each asset drawing and its copy in this layer: the linked copies, else new ones.
  std::vector<std::pair<Uuid, Uuid>> copies;
  if (linked) {
    const auto& sheet = *candidate.find_group(layer)->drawing_sheet;
    const auto& children = candidate.find_group(layer)->children;
    for (const auto& drawing : origin->children) {
      const auto link = std::ranges::find_if(sheet.library_links, [&](const DrawingLibraryLink& entry) {
        return entry.asset == asset && entry.source == drawing && std::ranges::find(children, entry.drawing) != children.end();
      });
      if (link == sheet.library_links.end()) { copies.clear(); break; }
      copies.emplace_back(drawing, link->drawing);
    }
  }
  const bool fresh = copies.empty();
  if (fresh) {
    // Imports take top-level roots: lift the drawings out of the asset's layer first.
    auto staging = source;
    const auto* asset_board = staging.owning_artboard(roots.front());
    if (!asset_board || !staging.hierarchy.move_hierarchy(origin->children, {asset_board->id, std::nullopt, 0}))
      return failure("The asset's drawings cannot be read");
    std::string error;
    const auto index = candidate.find_group(layer)->children.size();
    const auto created = candidate.import_hierarchy(staging, origin->children, {artboard, layer, index}, error);
    if (created.size() != origin->children.size()) return failure(error.empty() ? "The drawings could not be inserted" : error);
    for (std::size_t i = 0; i < created.size(); ++i) copies.emplace_back(origin->children[i], created[i]);
  }
  const auto copy_of = [&](const Uuid& drawing) {
    const auto found = std::ranges::find(copies, drawing, &std::pair<Uuid, Uuid>::first);
    return found == copies.end() ? Uuid{} : found->second;
  };
  auto value = *candidate.find_group(layer);
  auto& sheet = *value.drawing_sheet;
  if (fresh)
    for (const auto& [drawing, copy] : copies) {
      std::erase_if(sheet.library_links, [&](const DrawingLibraryLink& entry) { return entry.asset == asset && entry.source == drawing; });
      sheet.library_links.push_back({asset, drawing, copy});
      if (const auto role = drawing_role(*origin->drawing_sheet, drawing); role != DrawingRole::none) core::set_drawing_role(sheet, copy, role);
    }
  // The cycle's timing from the playhead, repeated; an untimed asset exposes each drawing once.
  auto timing = origin->drawing_sheet->exposures;
  if (timing.empty()) {
    const auto length = std::max(1, editor_.tools_.drawing_session.exposure);
    for (std::size_t i = 0; i < origin->children.size(); ++i)
      timing.push_back({std::int32_t(i) * length, std::int32_t(i + 1) * length, origin->children[i]});
  }
  const std::int64_t first = timing.front().start, period = timing.back().end - first;
  const std::int64_t start = editor_.timeline_.current_frame;
  for (std::int32_t cycle = 0; cycle < repeat; ++cycle)
    for (const auto& exposure : timing) {
      const auto from = start + cycle * period + (exposure.start - first), to = from + (exposure.end - exposure.start);
      if (from < -kDrawingFrameLimit || to > kDrawingFrameLimit ||
          !assign_drawing_exposure(sheet, std::int32_t(from), std::int32_t(to), exposure.drawing.empty() ? Uuid{} : copy_of(exposure.drawing)))
        return failure("The inserted timing exceeds the frame range or the layer's limits");
    }
  if (!sheet.mouth_chart && origin->drawing_sheet->mouth_chart) {
    auto chart = *origin->drawing_sheet->mouth_chart;
    for (auto& phoneme : chart.phonemes) phoneme.drawing = phoneme.drawing.empty() ? Uuid{} : copy_of(phoneme.drawing);
    chart.dialogue = {};
    sheet.mouth_chart = std::move(chart);
  }
  if (!candidate.replace_group(layer, std::move(value))) return failure("The inserted drawings were rejected");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(fresh ? "Insert Drawings" : "Insert Linked Drawings", before);
  return {true, {}};
}

}  // namespace vecto::core
