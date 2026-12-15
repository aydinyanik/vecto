#pragma once
// The file a Data Source chose for an image (docs/features/data-sources.md 6.4): a fixed link
// writes it to the sampled image, and an Image Source Field layer picks one row per clone. Both
// live on the evaluation pass only; the authored image is never changed.
#include "vecto/core/eval_context.hpp"
#include "vecto/core/image_intent.hpp"

#include <optional>
#include <string>

namespace vecto::core {

class Document;

// The resolved file `image` shows, or empty to show its authored source. The topmost enabled
// layer whose cell names a file wins; a missing row or an empty cell leaves the value below it.
[[nodiscard]] std::string sample_image_source(const EvalContext& eval, const Document& document,
                                              const ImageIntent& image);

// Where a chosen image sits in the authored frame (Image Fit). `width` and `height` are the
// visible rectangle, centered on the frame; with Fill the image itself is the larger `drawn`
// rectangle, cropped to the frame.
struct ImagePlacement final {
  double width{};
  double height{};
  std::optional<Rect> drawn;
};
[[nodiscard]] ImagePlacement place_image(const ImageIntent& image, const ImagePixels* pixels);

}  // namespace vecto::core
