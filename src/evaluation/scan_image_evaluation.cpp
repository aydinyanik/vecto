#include "scan_image_evaluation.hpp"

#include "vecto/core/drawing_sheet.hpp"

#include <array>

namespace vecto::core {
namespace {

// Queues the streamed scans of `drawing` (itself or its direct children).
void request_drawing_scans(const Document& document, const Uuid& drawing) {
  const auto request = [&](const Uuid& id) {
    if (const auto* image = document.raster.find_image(id); image && image->streamed && image->video_source)
      (void)image->video_source->render_frame(0, false);
  };
  request(drawing);
  if (const auto* children = document.children_of(drawing))
    for (const auto& child : *children) request(child);
}

bool streamed_scan(const Document& document, const DrawItem& item) {
  if (item.image_key.empty()) return false;
  const auto* image = document.raster.find_image(item.source.empty() ? item.owner : item.source);
  return image && image->streamed;
}

}  // namespace

void sample_scan_image(const Document& document, const ImageIntent& image, double frame, bool wait,
                       DrawItem& item, bool& exact) {
  const GroupIntent* layer = nullptr;
  for (auto cursor = document.parent_of(image.id); cursor && !layer; cursor = document.parent_of(*cursor))
    if (const auto* group = document.find_group(*cursor); group && group->drawing_sheet) layer = group;
  if (layer && !wait)
    if (const auto at = drawing_exposure_at(*layer->drawing_sheet, frame)) {
      // Flipping and playback move on: the next two exposures, then the previous one.
      const auto& exposures = layer->drawing_sheet->exposures;
      for (const auto offset : std::array<std::ptrdiff_t, 3>{2, 1, -1}) {
        const auto index = std::ptrdiff_t(*at) + offset;
        if (index >= 0 && index < std::ptrdiff_t(exposures.size()) && !exposures[std::size_t(index)].drawing.empty())
          request_drawing_scans(document, exposures[std::size_t(index)].drawing);
      }
    }
  bool sample_exact = true;
  item.image_pixels = image.video_source->render_frame(0, wait, &sample_exact);
  exact = sample_exact && item.image_pixels;
}

void apply_scan_cleanup(const Document& document, const DrawingSheetIntent& sheet, DrawItemRuns& items) {
  const auto& cleanup = sheet.scan_cleanup;
  bool scans = false;
  items.for_each([&](const DrawItem& item, Point) { scans = scans || streamed_scan(document, item); });
  if (!scans) return;
  for (auto& item : items.edit())
    if (streamed_scan(document, item)) item.scan_cleanup = cleanup && cleanup->enabled ? cleanup : std::nullopt;
}

}  // namespace vecto::core
