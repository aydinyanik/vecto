// Image Source by Data Source (docs/features/data-sources.md 6.4).
#include "image_source_sampling.hpp"

#include "data_source_field_sampler.hpp"
#include "effector_field_evaluator.hpp"
#include "text_field_sampling.hpp"
#include "vecto/core/data_image_files.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/text_field_targets.hpp"

#include <algorithm>

namespace vecto::core {

std::string sample_image_source(const EvalContext& eval, const Document& document, const ImageIntent& image) {
  if (!image_source_target(image)) return {};
  auto file = image.data_file;
  if (image.field_assignments.empty()) return file;
  for (const auto& layer : field_layers_for_target(image.field_assignments, kImageSource)) {
    if (!layer.enabled || layer.strength <= 0.0 || !text_valued_layer(document, layer)) continue;
    const auto* field = document.find_field(layer.field_id);
    if (!field->enabled) continue;
    const auto prepared = prepare_data_source_field(eval, document, *field);
    if (!prepared || !prepared->table) continue;
    const auto read = read_data_source_field(field->data_source, *prepared->table, prepared->column, prepared->decimal,
                                             field_layer_ordinal(eval, layer));
    if (!read.text) continue;
    if (auto chosen = resolve_data_file(prepared->files_folder, *read.text); !chosen.empty()) file = std::move(chosen);
  }
  return file;
}

ImagePlacement place_image(const ImageIntent& image, const ImagePixels* pixels) {
  ImagePlacement placement{image.width, image.height, {}};
  if (image.fit == ImageFit::stretch || !pixels || !pixels->width || !pixels->height) return placement;
  const double aspect = static_cast<double>(pixels->width) * std::max(1, pixels->pixel_aspect_num) /
      (static_cast<double>(pixels->height) * std::max(1, pixels->pixel_aspect_den));
  const bool wider = aspect * image.height > image.width;
  if (image.fit == ImageFit::fit) {
    if (wider) placement.height = image.width / aspect;
    else placement.width = image.height * aspect;
    return placement;
  }
  const double width = wider ? image.height * aspect : image.width;
  const double height = wider ? image.height : image.width / aspect;
  placement.drawn = Rect{-width / 2, -height / 2, width, height};
  return placement;
}

}  // namespace vecto::core
