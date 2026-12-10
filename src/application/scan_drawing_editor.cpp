// Scanned drawings and reference guides (docs/features/painting-and-animation.md Stage 12a).
#include "vecto/core/editor.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

const GroupIntent* drawing_group(const Document& document, const Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->drawing_sheet ? group : nullptr;
}
}  // namespace

ActionResult DrawingLayerCommands::import_scan_drawings(std::vector<ImageIntent> scans, std::string name,
                                                        std::int32_t exposure,
                                                        std::optional<std::vector<std::int32_t>> numbers) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before importing scans");
  if (scans.empty()) return failure("Choose the scans to import");
  if (exposure < 1 || exposure > 1000) return failure("Expose each scan for 1 to 1000 frames");
  if (numbers && (numbers->size() != scans.size() || !std::ranges::is_sorted(*numbers, std::less_equal<>{}) ||
                  std::ranges::adjacent_find(*numbers) != numbers->end()))
    return failure("Scan numbers must increase");
  for (const auto& scan : scans)
    if (!scan.streamed || scan.video || scan.width < 1 || scan.height < 1) return failure("A scan was not prepared");
  const auto before = editor_.snapshot();
  Editor staged(editor_.session_.document);
  staged.session_.active_artboard_id = editor_.session_.active_artboard_id;
  staged.session_.selection = editor_.session_.selection;
  if (const auto created = staged.drawing_layers.create_drawing_layer(CreationMode::normal); !created.ok) return created;
  if (!staged.session_.selection.primary) return failure("Drawing Layer creation was rejected");
  const auto layer = *staged.session_.selection.primary;
  auto candidate = std::move(staged.session_.document);
  const auto* board = candidate.owning_artboard(layer);
  if (!board || !drawing_group(candidate, layer)) return failure("Drawing Layer creation was rejected");
  const auto artboard = board->id;
  // Drop the empty starting drawing; the scans are the drawings.
  auto value = *candidate.find_group(layer);
  const auto starters = value.children;
  value.name = name.empty() ? "Scans" : std::move(name);
  value.drawing_sheet = DrawingSheetIntent{};
  value.drawing_sheet->scan_cleanup.emplace();
  if (!candidate.replace_group(layer, value) || (!starters.empty() && !candidate.erase_nodes(starters)))
    return failure("Drawing Layer creation was rejected");
  // One scale for every scan of the import: the largest fits the artboard.
  double widest{}, tallest{};
  for (const auto& scan : scans) { widest = std::max(widest, scan.width); tallest = std::max(tallest, scan.height); }
  const double scale = std::min(board->width / widest, board->height / tallest);
  const auto layer_world = candidate.world_matrix(layer);
  const auto inverse_layer = layer_world ? inverse(*layer_world) : std::nullopt;
  if (!inverse_layer || !std::isfinite(scale) || scale <= 0) return failure("The artboard cannot hold the scans");
  const auto centre = transform_point(*inverse_layer,
      transform_point(affine_from(board->transform), {board->width / 2, board->height / 2}));
  const auto start = editor_.timeline_.current_frame;
  auto sheet = *candidate.find_group(layer)->drawing_sheet;
  for (std::size_t i = 0; i < scans.size(); ++i) {
    const auto label = numbers ? std::to_string((*numbers)[i]) : std::to_string(i + 1);
    const auto drawing = candidate.create_group({artboard, layer, i}, {}, label);
    auto scan = std::move(scans[i]);
    scan.name = "Scan";
    scan.width *= scale; scan.height *= scale;
    scan.transform = {};
    scan.transform.position = centre;
    PaintLayerIntent cleanup;
    cleanup.name = "Cleanup";
    if (drawing.empty() || candidate.raster.create_image({artboard, drawing, 0}, std::move(scan)).empty() ||
        candidate.raster.create_paint_layer({artboard, drawing, 1}, std::move(cleanup)).empty())
      return failure("A scan could not be added");
    const std::int64_t from = numbers ? std::int64_t(start) + ((*numbers)[i] - numbers->front())
                                      : std::int64_t(start) + std::int64_t(i) * exposure;
    const std::int64_t to = numbers && i + 1 < scans.size() ? std::int64_t(start) + ((*numbers)[i + 1] - numbers->front())
                                                            : from + exposure;
    if (from < -kDrawingFrameLimit || to > kDrawingFrameLimit ||
        !assign_drawing_exposure(sheet, std::int32_t(from), std::int32_t(to), drawing))
      return failure("The scans exceed the frame range");
  }
  value = *candidate.find_group(layer);
  value.drawing_sheet = std::move(sheet);
  const auto end = value.drawing_sheet->exposures.back().end;
  if (!candidate.replace_group(layer, std::move(value))) return failure("The scans could not be exposed");
  // The timeline grows to show every scan, as placed video does.
  const auto& timeline = candidate.timeline(artboard);
  if (end - 1 > timeline.playback_end &&
      !candidate.set_artboard_timeline(artboard, timeline.fps, timeline.playback_start, end - 1))
    return failure("Cannot extend the timeline for these scans");
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = {layer};
  editor_.session_.selection.primary = layer;
  editor_.session_.selection.range_anchor = layer;
  editor_.evaluate();
  editor_.push_history("Import Scans", before);
  return {true, {}};
}

std::vector<Uuid> DrawingLayerCommands::scan_images(const Uuid& layer) const {
  std::vector<Uuid> images;
  const auto& document = editor_.session_.document;
  const auto* group = drawing_group(document, layer);
  if (!group) return images;
  for (const auto& drawing : group->children) {
    const auto add = [&](const Uuid& id) {
      if (const auto* image = document.raster.find_image(id); image && image->streamed) images.push_back(id);
    };
    add(drawing);
    if (const auto* children = document.children_of(drawing))
      for (const auto& child : *children) add(child);
  }
  return images;
}

ActionResult DrawingLayerCommands::apply_scan_registration(const Uuid& layer, const ScanRegistration& marks,
                                                           const std::vector<std::pair<Uuid, TransformIntent>>& placements) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit before registering scans");
  if (!valid_scan_registration(marks)) return failure("Invalid register marks");
  auto candidate = editor_.session_.document;
  const auto* group = drawing_group(candidate, layer);
  if (!group) return failure("Select a scanned Drawing Layer");
  const auto images = scan_images(layer);
  for (const auto& [id, transform] : placements) {
    const auto* image = candidate.raster.find_image(id);
    if (!image || std::ranges::find(images, id) == images.end()) return failure("A registered scan is no longer in the layer");
    if (candidate.effective_lock(id, LockScope::transform) || candidate.effective_lock(id, LockScope::full_branch))
      return failure("Unlock the scans before registering them");
    auto value = *image;
    value.transform = transform;
    if (!candidate.raster.replace_image(id, std::move(value))) return failure("A registered placement was rejected");
  }
  auto value = *group;
  value.drawing_sheet->scan_registration = marks;
  if (!candidate.replace_group(layer, std::move(value))) return failure("Invalid register marks");
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Register Scans", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::set_guides(const std::vector<Uuid>& ids, bool guide) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Finish the active edit first");
  if (ids.empty()) return failure("Select the objects to use as guides");
  auto candidate = editor_.session_.document;
  if (!candidate.set_guide(ids, guide)) return {true, {}};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(guide ? "Make Guide" : "Clear Guide", before);
  return {true, {}};
}

}  // namespace vecto::core
