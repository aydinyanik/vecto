#pragma once
// Image Trace of a graph image (docs/features/procedural-materials.md, section 4.3; MAT-008): the
// one way from the image part back to geometry. The image nodes reaching the node's Image input
// are rendered and read back once per input revision, and traced, on the renderer's preparing
// job (GraphEvaluationCache::rendered_images), never on the evaluation thread. While a trace
// runs the node keeps its previous result and marks the pass pending; output waits for it.
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"

#include <optional>
#include <string>

namespace vecto::core::graph_engine {

// `intent` holds the node's settings; the result is graph-owner-local geometry.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_image_trace(GraphPass& pass, const Context& ctx,
                                                                   const GenerateModifierIntent& intent,
                                                                   const AffineTransform& owner_world,
                                                                   std::string& error);

}  // namespace vecto::core::graph_engine
