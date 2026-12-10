#pragma once
// Object graph image sources (docs/features/procedural-materials.md, section 4.1): Rasterize
// and Object Image draw an evaluated scene into their slot of the graph's image part.

#include "vecto/core/document_value_types.hpp"

class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
}  // namespace vecto::core

namespace vecto::renderer {
struct SceneDrawMetrics;
}  // namespace vecto::renderer

namespace vecto::renderer::detail {

// Draws `source`'s scene (Rasterize's geometry or Object Image's object) into `surface`, the
// owner-local raster `bounds` at `scale`, then passes it on as its Channel says: as drawn,
// or as an opaque grey image of its alpha or luminance across its frame. Returns false
// when a surface could not be made.
bool draw_graph_image_source(SkSurface& surface, const core::EvaluatedEffect& source, core::Rect bounds, double scale,
                             SceneDrawMetrics& metrics);

}  // namespace vecto::renderer::detail
