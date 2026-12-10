#include "image_trace_preview.hpp"

namespace vecto::ui::windows {

void append_image_trace_path_nodes(const core::CanonicalPath& path,
    core::AffineTransform world, renderer::CanvasOverlay& overlay) {
  auto& nodes = overlay.path_nodes;
  const auto first = nodes.size();
  auto contour = first;
  const auto append = [&](core::Point position,
                          std::optional<core::Point> incoming = std::nullopt) {
    renderer::PathNodeOverlay node;
    node.anchor = position;
    node.incoming = incoming;
    node.selected = true;
    nodes.push_back(std::move(node));
  };
  const auto quadratic_handle = [](core::Point anchor, core::Point control) {
    return core::Point{anchor.x + (control.x - anchor.x) * (2.0 / 3.0),
                       anchor.y + (control.y - anchor.y) * (2.0 / 3.0)};
  };
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case core::PathVerb::move:
        contour = nodes.size();
        append(element.points[0]);
        break;
      case core::PathVerb::line:
        append(element.points[0]);
        break;
      case core::PathVerb::quadratic:
        if (nodes.size() > contour) {
          nodes.back().outgoing = quadratic_handle(nodes.back().anchor, element.points[0]);
          append(element.points[1], quadratic_handle(element.points[1], element.points[0]));
        }
        break;
      case core::PathVerb::cubic:
        if (nodes.size() > contour) {
          nodes.back().outgoing = element.points[0];
          append(element.points[2], element.points[1]);
        }
        break;
      case core::PathVerb::close:
        if (nodes.size() > contour + 1 &&
            std::abs(nodes[contour].anchor.x - nodes.back().anchor.x) <= 1.0e-10 &&
            std::abs(nodes[contour].anchor.y - nodes.back().anchor.y) <= 1.0e-10) {
          if (nodes.back().incoming) nodes[contour].incoming = nodes.back().incoming;
          nodes.pop_back();
        }
        contour = nodes.size();
        break;
    }
  }
  // Canonical coordinates above are local to this evaluated region. Handles and
  // anchors enter the shared node-tool overlay in document/world coordinates.
  for (auto index = first; index < nodes.size(); ++index) {
    auto& node = nodes[index];
    node.anchor = core::transform_point(world, node.anchor);
    if (node.incoming) node.incoming = core::transform_point(world, *node.incoming);
    if (node.outgoing) node.outgoing = core::transform_point(world, *node.outgoing);
  }
  if (nodes.size() != first) overlay.show_path_nodes = true;
}

void append_image_trace_preview(const core::Document& document,
    const core::EvaluatedScene& scene, std::span<const core::Uuid> selection,
    renderer::CanvasOverlay& overlay) {
  visit_image_trace_output(document, scene, selection, [&](const core::DrawItem& item) {
    append_image_trace_path_nodes(*item.path, item.world_matrix, overlay);
  });
}

}  // namespace vecto::ui::windows
