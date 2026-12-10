#pragma once
// Sources of an object graph's image part (docs/features/procedural-materials.md, sections 4.1
// and 4.4): an object whose graph draws an image is drawn by one carrier item that runs the
// graph, whatever its geometry is made of. Rasterize draws the geometry wired into it with
// its own fills, and Object Image of the object itself draws the object's own geometry with
// its fill and stroke (Original). Both are evaluated scenes placed in the object's space.

#include "vecto/core/evaluator.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_image_outputs.hpp"

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::core {

class Document;
struct GraphEvaluation;

// The object `node` whose graph draws an image, drawn by `items` (its evaluated items, each
// carrying the graph program first; empty when it has no geometry of its own): replaces them
// with the one item that runs the graph, and gives its Rasterize and Object Image (Original
// of this object) members their scenes. `node_matrix` places the object in the document.
// `view` (the canvas's channel view of `node`, null for Main) swaps in the program of that
// output or of the Viewer (section 6.1).
// Returns false, leaving `items` unchanged, when no graph of `node` draws an image.
bool make_graph_image_carrier(const Document& document, const Uuid& node, const Uuid& owner, const Uuid& artboard,
                              AffineTransform node_matrix, const GraphEvaluation& graphs, std::vector<DrawItem>& items,
                              std::optional<EvaluationWarning>& warning, const GraphChannelView* view = nullptr);

// What an Image Trace's image is drawn from (section 4.3, MAT-008): this pass's geometry wired
// into its Rasterize nodes (keyed by graph_rasterize_key) and other objects' evaluated
// world-space items for its Object Image nodes.
struct GraphTraceSources final {
  std::unordered_map<std::string, GraphGeometryPtr> rasterized;
  std::function<const std::vector<DrawItem>*(const Uuid& object, std::string& error)> objects;
};

// The item the renderer draws to read the image `program` (graph_trace_program) of object
// `node` makes, in `node`'s own space: Rasterize draws there, so moving the object keeps the
// image. Null with `error` when a source cannot be drawn: an Object Image of `node` itself
// (the trace may change what it reads) or an empty image.
[[nodiscard]] std::optional<DrawItem> make_graph_trace_item(const Document& document, const Uuid& node,
                                                            const Uuid& artboard, const AffineTransform& node_matrix,
                                                            EvaluatedStyleProgram program,
                                                            const GraphTraceSources& sources, std::string& error);

// Whether two items from make_graph_trace_item draw the same image: equal frames, settings and
// drawn sources, compared by content (each evaluation builds its own scenes and schedules).
[[nodiscard]] bool same_graph_trace_item(const DrawItem& a, const DrawItem& b);

}  // namespace vecto::core
