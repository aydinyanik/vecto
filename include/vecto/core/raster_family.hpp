#pragma once
// Raster family: placed images and paint layers.

#include "vecto/core/document_value_types.hpp"

#include <vector>

namespace vecto::core {

class Document;
struct HierarchyTarget;
struct ImageIntent;
struct PaintLayerIntent;
struct AudioCurveProbe;

// Document's raster family, reached as `document.raster`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class RasterFamily final {
public:
  explicit RasterFamily(Document& document) noexcept : document_(document) {}
  RasterFamily(const RasterFamily&) = delete;
  RasterFamily& operator=(const RasterFamily&) = delete;
  [[nodiscard]] const std::vector<ImageIntent>& images() const noexcept;
  [[nodiscard]] const ImageIntent* find_image(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create_image(const HierarchyTarget&, ImageIntent);
  [[nodiscard]] bool replace_image(const Uuid&, ImageIntent);
  [[nodiscard]] bool set_audio_probes(const Uuid& owner, std::vector<AudioCurveProbe>);
  [[nodiscard]] bool set_audio_probe(const Uuid& owner, AudioCurveProbe);
  // Rasterize Image: the image becomes `layer` under the same id, so its children,
  // Styles, tags and references keep their target. Tracks only an image has go.
  [[nodiscard]] bool replace_image_with_paint_layer(const Uuid&, PaintLayerIntent layer);
  [[nodiscard]] const std::vector<PaintLayerIntent>& paint_layers() const noexcept;
  [[nodiscard]] const PaintLayerIntent* find_paint_layer(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create_paint_layer(const HierarchyTarget&, PaintLayerIntent);
  [[nodiscard]] bool replace_paint_layer(const Uuid&, PaintLayerIntent);
  // Resamples existing pixels to a new density (bilinear); refuses floating pixels.
  [[nodiscard]] bool resample_paint_layer(const Uuid&, double density);

private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

// A render-pass image that draws nowhere: hidden with its ancestors at every frame
// (no visibility keys) and not a Mask source. Its pixels are not decoded (PASS-001).
[[nodiscard]] bool image_pass_deferred(const Document&, const ImageIntent&);

}  // namespace vecto::core
