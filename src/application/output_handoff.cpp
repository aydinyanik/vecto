#include "vecto/application/output_handoff.hpp"

#include "vecto/application/exposure_sheet.hpp"
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/document_properties.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::application {
namespace {

void hide(core::Document& document, const core::Uuid& id) {
  auto* object = document.mutable_object_of(id);
  if (!object) return;
  object->visibility = core::Visibility::off;
  if (const auto* track = document.find_composed_read_animation_track(id, std::string(core::kNodeVisibility)))
    (void)document.delete_animation_track(track->id);
}

OutputBatchFile file(const std::shared_ptr<const OutputSnapshot>& source, std::int32_t frame, std::filesystem::path destination,
                     OutputFrameRange range) {
  OutputSnapshot metadata;
  metadata.artboard = source->artboard; metadata.source_revision = source->source_revision;
  metadata.frame = frame; metadata.preset = source->preset; metadata.size = source->size;
  metadata.render_setting = source->render_setting; metadata.render_setting_name = source->render_setting_name;
  OutputBatchFile result;
  result.snapshot = std::move(metadata);
  result.destination = std::move(destination);
  result.sequence_source = source;
  result.sequence_range = range;
  return result;
}

}  // namespace

std::string output_name_part(std::string_view text) {
  std::string result;
  for (const char c : text) result += std::string_view("/\\:*?\"<>|").find(c) == std::string_view::npos && c >= 0x20 ? c : '_';
  while (!result.empty() && (result.back() == ' ' || result.back() == '.')) result.pop_back();
  return result.empty() ? std::string("untitled") : result;
}

void solo_output_layer(OutputSnapshot& snapshot, const core::Uuid& layer) {
  auto& document = snapshot.document;
  if (!document.object_of(layer)) throw std::runtime_error("The layer to render is no longer available");
  for (auto cursor = std::optional{layer}; cursor;) {
    const auto parent = document.parent_of(*cursor);
    const auto* siblings = parent ? document.children_of(*parent) : nullptr;
    const auto* board = document.find_artboard(snapshot.artboard);
    const auto& around = siblings ? *siblings : board->children;
    const auto keep = *cursor;
    for (const auto& sibling : std::vector(around)) if (sibling != keep) hide(document, sibling);
    cursor = parent;
  }
  if (const auto* board = document.find_artboard(snapshot.artboard))
    if (!document.set_artboard_background(board->id, board->background, true) && !board->transparent_background)
      throw std::runtime_error("The artboard cannot render on a transparent background");
  snapshot.preset.format = core::OutputFormat::png;
}

OutputBatch make_layer_sequences(const OutputSnapshot& source, const std::vector<core::Uuid>& layers, OutputFrameRange range,
                                 const std::filesystem::path& folder) {
  const auto frames = output_frame_count(range);
  if (layers.empty()) throw std::runtime_error("Layer sequences need at least one layer");
  OutputBatch job;
  job.tracked = true;
  job.sequence = true;
  const auto* board = source.document.find_artboard(source.artboard);
  for (const auto& layer : layers) {
    auto solo = source;
    solo_output_layer(solo, layer);
    const auto shared = std::make_shared<const OutputSnapshot>(std::move(solo));
    const auto prefix = folder / (output_name_part(board ? board->name : "") + "_" + output_name_part(source.document.name_of(layer)));
    for (unsigned i = 0; i < frames; ++i) {
      const auto frame = std::int32_t(range.start + std::int64_t(i) * range.step);
      job.files.push_back(file(shared, frame, output_frame_filename(prefix, frame, core::OutputFormat::png), range));
    }
  }
  return job;
}

OutputBatch make_cel_images(const OutputSnapshot& source, const std::vector<core::Uuid>& layers, const std::filesystem::path& folder) {
  OutputBatch job;
  job.tracked = true;
  job.sequence = true;
  const auto sheet = exposure_sheet(source.document, source.artboard);
  for (const auto& layer : layers) {
    const auto* group = source.document.find_group(layer);
    if (!group || !group->drawing_sheet) throw std::runtime_error("Per-drawing images need Drawing Layers");
    auto solo = source;
    solo_output_layer(solo, layer);
    const auto shared = std::make_shared<const OutputSnapshot>(std::move(solo));
    const auto column = std::ranges::find(sheet.columns, layer, &ExposureSheet::Column::layer);
    std::vector<core::Uuid> seen;
    // The exposures as they play, clips included.
    const auto shown = *core::drawing_sheet_for_edit(source.document, layer);
    for (const auto& exposure : shown.exposures) {
      if (exposure.drawing.empty() || std::ranges::find(seen, exposure.drawing) != seen.end()) continue;
      seen.push_back(exposure.drawing);
      // The sheet's label for the drawing, else its position among the layer's drawings.
      std::string label;
      if (column != sheet.columns.end() && exposure.start >= sheet.first && exposure.start <= sheet.last)
        label = column->cells[std::size_t(exposure.start - sheet.first)];
      if (label.empty() || label == "X")
        label = std::to_string(std::ranges::find(group->children, exposure.drawing) - group->children.begin() + 1);
      auto destination = folder / (output_name_part(group->name) + "_" + output_name_part(label) + ".png");
      job.files.push_back(file(shared, exposure.start, std::move(destination), {exposure.start, exposure.start, 1}));
    }
  }
  if (job.files.empty()) throw std::runtime_error("The chosen layers expose no drawings");
  return job;
}

}  // namespace vecto::application
