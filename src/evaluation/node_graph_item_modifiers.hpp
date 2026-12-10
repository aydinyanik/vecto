#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph.hpp"

#include <memory>
#include <span>

namespace vecto::core {
// Graph adapters for the item-level native modifiers (Halftone, Speed Lines, Point Loom,
// Packing, Circle Packing, Morph). Each runs the hierarchy's native entry point on items
// synthesized from graph members in graph-owner-local space (world = identity).
struct GraphItemModifierInputs final {
  GraphGeometryPtr shape, target;
  std::vector<GraphGeometryPtr> stops; // Morph Stop 2.. in socket order.
  std::string tone_attribute;
};
[[nodiscard]] bool graph_item_modifier(GenerateModifierKind) noexcept;
// `intent.id` stays the configured scratch owner: natives resolve its artboard.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_item_modifier(const Document&,
    const GenerateModifierIntent& intent, const Uuid& node, const GraphGeometry& input,
    const GraphItemModifierInputs&, double time_seconds, const GeometryEvaluationContext&, std::string& error);

namespace graph_items {
// Provenance rides in knife_piece_index (member index + 1), which the item natives copy.
[[nodiscard]] DrawItem item_of(const GraphGeometry::Member&, std::size_t member, std::uint32_t group);
[[nodiscard]] std::vector<DrawItem> items_of(const GraphGeometry&);
[[nodiscard]] const GraphGeometry::Member* provenance(const GraphGeometry&, const DrawItem&);
[[nodiscard]] bool closed(const CanonicalPath&);
[[nodiscard]] GraphGeometry::Member member_of(const DrawItem&, std::uint32_t index, std::uint32_t count);
// Bounded, graph-owned native cache per node. A taken cache is exclusive to the caller
// and returned afterwards; concurrent evaluations of one node get a fresh one.
[[nodiscard]] std::shared_ptr<void> take_cache(const std::string& key);
void return_cache(const std::string& key, std::shared_ptr<void>);
} // namespace graph_items

std::optional<GraphValue> evaluate_graph_halftone(const Document&, const GenerateModifierIntent&, const Uuid& node,
    const GraphGeometry& input, const GraphItemModifierInputs&, double time_seconds, std::string& error);
std::optional<GraphValue> evaluate_graph_speed_lines(const Document&, const GenerateModifierIntent&,
    const GraphGeometry& input, double time_seconds, const GeometryEvaluationContext&, std::string& error);
std::optional<GraphValue> evaluate_graph_point_loom(const GenerateModifierIntent&, const GraphGeometry& input,
    const GeometryEvaluationContext&, std::string& error);
} // namespace vecto::core
