#pragma once
// Path points as node-graph properties (TRACK-002 Follow Surface; docs/features/motion-tracking.md 9):
// each anchor's Position and its In / Out handles ("path.point.<anchor id>.position", ".incoming",
// ".outgoing"; path-local coordinates, handles anchor-relative, a zero handle clears it) are Vec2D
// sockets of their own scope, "path.point.", so only a Write or Read node of that scope lists them
// and ordinary Write nodes keep their catalog. They are the same animatable channels the Pen and
// the path animation edit (path_point_authored_properties.inc); a graph write is a disposable
// overlay like any other. All point writes of one path publish together (node_graph_coupled_writes).
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct GraphWriteProperty;

inline constexpr std::string_view kPathPointGraphScope = "path.point.";
inline constexpr std::array<std::string_view, 3> kPathPointGraphFields{"position", "incoming", "outgoing"};
// "path.point.<anchor>.<field>" (the Vec2D socket; its channels append ".x" / ".y").
[[nodiscard]] std::string path_point_graph_property(const Uuid& anchor, std::string_view field);
// Appends `owner`'s point sockets (a path's anchors in contour order) to `out`; with `candidates`
// only those named by a candidate id (the socket or one of its channels).
void append_path_point_graph_properties(const Document&, const Uuid& owner, const std::vector<std::string_view>* candidates,
                                        std::vector<GraphWriteProperty>& out);
}  // namespace vecto::core
