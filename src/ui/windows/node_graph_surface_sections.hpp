#pragma once
#include <span>
#include <string_view>

namespace vecto::ui::windows {
// The Surface Output's settings as its card and the Material's Surface tab show them, Blender
// style: the main inputs first, the rest in folded sections (shader-graph.md 10.2). Presentation
// only; the node's ports keep the schema order.
struct NodeGraphSurfaceSection {
  // Empty for the main inputs, which are always shown.
  std::string_view title;
  // The help ID of the section header; empty for the main inputs.
  std::string_view help;
  std::span<const std::string_view> properties;
};
std::span<const NodeGraphSurfaceSection> node_graph_surface_sections();
}
