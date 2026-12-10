#include "generate_trim_internal.hpp"

#include <algorithm>

namespace vecto::geometry::trim_detail {
namespace {

void append_edge(core::CanonicalPath& path, const Cubic& edge, bool& connected) {
  if (!connected || path.elements.back().points[2] != edge.start)
    path.elements.push_back({core::PathVerb::move, {{edge.start, {}, {}}}});
  if (edge.source) {
    auto source = *edge.source;
    source.element = path.elements.size();
    path.cubic_sources.push_back(source);
  }
  path.elements.push_back({core::PathVerb::cubic, {{edge.control1, edge.control2, edge.end}}});
  connected = true;
}

void append_passthrough(const core::CanonicalPath& input,
    const core::curl_detail::Contour& contour, std::size_t first_element,
    std::size_t source_index, const std::vector<const core::CubicSourceSpan*>& sources, GenerateResult& result) {
  core::CanonicalPath path;
  path.fill_rule = input.fill_rule;
  path.elements = contour.original;
  const auto contour_id = core::path_contour_source(input, first_element);
  if (!contour_id.empty()) path.contour_sources.push_back({contour_id, 0, path.elements.size()});
  for (std::size_t i = first_element; !sources.empty() && i < first_element + contour.original.size(); ++i)
    if (sources[i]) {
      auto source = *sources[i];
      source.element -= first_element;
      path.cubic_sources.push_back(std::move(source));
    }
  update_bounds(path);
  result.paths.push_back({std::move(path), GenerateRole::primary, source_index});
}

}  // namespace

void append_trim_networks(const core::CanonicalPath& input, std::size_t source_index,
    std::uint32_t field_offset, double& total_length,
    std::vector<IndexedContour>& domains, GenerateResult& result) {
  // Share Curl's immutable geometry-keyed graph and bounded LRU. Growth does no
  // extra work, and changing Trim ranges never invalidates the connection cache.
  const auto graph = core::curl_detail::prepare_curl_network(input);
  if (!graph->warning.empty()) {
    result.warning = graph->warning;
    result.paths.push_back({input, GenerateRole::primary, source_index});
    return;
  }
  auto sources = std::make_shared<std::vector<const core::CubicSourceSpan*>>();
  if (!input.cubic_sources.empty()) {
    sources->resize(input.elements.size());
    for (const auto& source : input.cubic_sources)
      if (source.matches(input) && !(*sources)[source.element]) (*sources)[source.element] = &source;
  }
  std::vector<std::size_t> component_domains(graph->components.size(), core::curl_detail::kNoConnection);
  std::size_t element = 0;
  for (std::size_t c = 0; c < graph->contours.size(); ++c) {
    const auto& contour = graph->contours[c];
    const auto first_element = element;
    element += contour.original.size();
    const auto& edges = graph->contour_edges[c];
    if (edges.empty()) {
      append_passthrough(input, contour, first_element, source_index, *sources, result);
      continue;
    }
    const auto component_index = graph->nodes[graph->edges[edges.front()].start].component;
    const auto& component = graph->components[component_index];
    if (component.cyclic) {
      result.warning = "Connected Network Trim requires open branching networks; cyclic components are passed through";
      append_passthrough(input, contour, first_element, source_index, *sources, result);
      continue;
    }
    auto& index = component_domains[component_index];
    if (index == core::curl_detail::kNoConnection) {
      index = domains.size();
      IndexedContour domain;
      domain.contour.start = graph->nodes[component.order.front()].point;
      domain.index = static_cast<std::uint32_t>(index);
      domain.field_index = field_offset + static_cast<std::uint32_t>(c);
      domain.source_index = source_index;
      domain.length = component.length;
      domain.preceding_length = total_length;
      domain.network = graph;
      domain.network_sources = sources;
      domains.push_back(std::move(domain));
      total_length += component.length;
    }
    domains[index].network_contours.emplace_back(c, first_element);
  }
}

std::optional<core::CanonicalPath> retained_network(const IndexedContour& domain,
    const core::CanonicalPath& input, double from, double to, std::size_t& work, bool& overflow) {
  if (to - from <= kEpsilon) return {};
  const double first = from * domain.length, last = to * domain.length;
  core::CanonicalPath output;
  output.fill_rule = input.fill_rule;
  const auto& graph = *domain.network;
  // Source spans come from the current input, not the cached geometry: identical
  // curves can carry different upstream provenance through animation/repetition.
  for (const auto& [c, source_element] : domain.network_contours) {
    bool connected = false;
    const auto& edges = graph.contour_edges[c];
    for (std::size_t i = 0; i < edges.size(); ++i) {
      if (++work > 2'000'000) { overflow = true; return {}; }
      const auto index = edges[i];
      const auto& edge = graph.edges[index];
      const auto& start = graph.nodes[edge.start];
      const auto& end = graph.nodes[edge.end];
      const bool reverse = start.parent_edge == index;
      const double distance = reverse ? end.distance : start.distance;
      const double lo = std::max(first, distance), hi = std::min(last, distance + edge.length);
      if (hi - lo <= kEpsilon) { connected = false; continue; }
      Cubic source{start.point, edge.segment.control1, edge.segment.control2, edge.segment.end, edge.length, {}};
      if (!domain.network_sources->empty())
        if (const auto* span = (*domain.network_sources)[source_element + i + 1]) source.source = *span;
      const double a = reverse ? edge.length - (hi - distance) : lo - distance;
      const double b = reverse ? edge.length - (lo - distance) : hi - distance;
      const auto piece = subcurve(source, cubic_parameter_at_length(source, a), cubic_parameter_at_length(source, b));
      if (piece) {
        const auto first_output = output.elements.size();
        append_edge(output, *piece, connected);
        core::inherit_selection(input, source_element + i + 1, output, first_output);
      }
    }
  }
  if (output.elements.empty()) return {};
  update_bounds(output);
  return output;
}

}  // namespace vecto::geometry::trim_detail
