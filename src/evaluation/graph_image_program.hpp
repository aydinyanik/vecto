#pragma once
// The image part of an object's node graphs (docs/features/procedural-materials.md, section
// 4.3): its FX nodes run as an FX Graph program that the renderer draws like any Style's FX.

#include "vecto/core/evaluator.hpp"
#include "vecto/core/graph_image_outputs.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

class Document;

// The highest enabled graph of object `owner` with an Image Output (through its instance
// link), or null when no graph of it draws an image.
[[nodiscard]] const NodeGraphTag* graph_image_graph(const Document& document, const Uuid& owner);

// When object `owner`'s highest enabled graph with an Image Output has image nodes, puts the
// program drawing its Main output first in `styles`: it draws every Style's fill and stroke
// (what Object Image reads) and replaces them with that output, so the Styles' own FX then
// apply to that result. Only image nodes reaching Main run; Object Image nodes reading a
// lower graph's output by name run that graph's nodes too. No change when no graph draws an
// image.
void insert_graph_image_program(const Document& document, const Uuid& owner, std::vector<EvaluatedStyleProgram>& styles,
                                std::optional<EvaluationWarning>* warning);

// The program the canvas runs in place of the Main one for a channel view (section 6.1): an
// output by name, or the Viewer's node. `viewer_member` names the Object Image member that
// draws the Viewer's geometry or value as outlines (empty when the Viewer shows an image node).
struct GraphChannelProgram final {
  EvaluatedStyleProgram program;
  Uuid viewer_member;
};
// Null for the Main view, or when the view no longer resolves (the canvas then shows Main).
[[nodiscard]] std::optional<GraphChannelProgram> graph_channel_program(const Document& document, const Uuid& owner,
                                                                       const GraphChannelView& view,
                                                                       std::optional<EvaluationWarning>* warning);

// The program an Image Trace node `trace` of object `owner`'s graph `tag` renders to read its
// image (section 4.3): only the image nodes reaching its Image input, `source`'s output
// `socket`, as Main would run them. Null when that graph is gone.
[[nodiscard]] std::optional<EvaluatedStyleProgram> graph_trace_program(const Document& document, const Uuid& owner,
                                                                       const Uuid& tag, const Uuid& trace,
                                                                       const Uuid& source, const std::string& socket,
                                                                       std::optional<EvaluationWarning>* warning);

}  // namespace vecto::core
