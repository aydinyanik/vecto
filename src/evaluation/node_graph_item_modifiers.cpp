#include "node_graph_item_modifiers.hpp"
#include "circle_packing_evaluator.hpp"
#include "graph_attribute_transfer.hpp"
#include "morph_evaluator.hpp"
#include "packing_evaluator.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/graph_attributes.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <list>
#include <mutex>

namespace vecto::core {
namespace graph_items {
namespace {
struct CacheRegistry final {
  std::mutex mutex;
  std::list<std::pair<std::string, std::shared_ptr<void>>> entries; // Most recent first.
};
CacheRegistry& registry() { static CacheRegistry instance; return instance; }
constexpr std::size_t kCacheSlots = 64;
} // namespace

bool closed(const CanonicalPath& path) {
  const auto moves = std::ranges::count(path.elements, PathVerb::move, &PathElement::verb);
  return moves && moves == std::ranges::count(path.elements, PathVerb::close, &PathElement::verb);
}

DrawItem item_of(const GraphGeometry::Member& member, std::size_t index, std::uint32_t group) {
  DrawItem item;
  item.owner = Uuid{"graph-member/" + std::to_string(index)};
  item.path = member.path;
  item.world_matrix = member.local_matrix;
  item.local_bounds = member.path->bounds;
  // Graph geometry has no stroke or effects: its extent is its geometry bounds plus the
  // one-unit antialiasing allowance the hierarchy gives unstroked paint.
  item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
  item.visual_bounds = padded(item.transformed_bounds, 1.0);
  item.canonical_filled_region = member.filled_region;
  // Open centerlines have no fill outline; they occupy their bounds like painted extents.
  if (!member.filled_region) item.stroke = StrokeIntent{};
  item.knife_piece_index = static_cast<std::uint32_t>(index + 1);
  item.instance_source_index = group;
  item.member_index = member.index;
  item.member_count = member.count;
  return item;
}

std::vector<DrawItem> items_of(const GraphGeometry& geometry) {
  std::vector<DrawItem> items;
  items.reserve(geometry.members.size());
  // Consecutive members of one multi-member index form one source group.
  std::uint32_t group = 0;
  for (std::size_t i = 0; i < geometry.members.size(); ++i) {
    const auto& member = geometry.members[i];
    if (i && !(member.count > 1 && member.index == geometry.members[i - 1].index)) ++group;
    items.push_back(item_of(member, i, group));
  }
  return items;
}

const GraphGeometry::Member* provenance(const GraphGeometry& geometry, const DrawItem& item) {
  return item.knife_piece_index && item.knife_piece_index <= geometry.members.size()
      ? &geometry.members[item.knife_piece_index - 1] : nullptr;
}

GraphGeometry::Member member_of(const DrawItem& item, std::uint32_t index, std::uint32_t count) {
  GraphGeometry::Member member{item.path, item.world_matrix, index, count, false};
  member.filled_region = closed(*item.path);
  return member;
}

std::shared_ptr<void> take_cache(const std::string& key) {
  auto& cache = registry();
  const std::scoped_lock lock{cache.mutex};
  const auto found = std::ranges::find(cache.entries, key, &std::pair<std::string, std::shared_ptr<void>>::first);
  if (found == cache.entries.end()) return {};
  auto value = std::move(found->second);
  cache.entries.erase(found);
  return value;
}

void return_cache(const std::string& key, std::shared_ptr<void> value) {
  if (!value) return;
  auto& cache = registry();
  const std::scoped_lock lock{cache.mutex};
  std::erase_if(cache.entries, [&](const auto& entry) { return entry.first == key; });
  cache.entries.emplace_front(key, std::move(value));
  while (cache.entries.size() > kCacheSlots) cache.entries.pop_back();
}
} // namespace graph_items

namespace {
using namespace graph_items;

// Rigid copies keep every attribute; reshaped members keep only their source's Curve values.
GraphGeometryPtr output_of(const std::vector<DrawItem>& items, const GraphGeometry& pool,
    const auto& index_of, std::uint32_t count) {
  auto output = std::make_shared<GraphGeometry>();
  output->members.reserve(items.size());
  for (const auto& item : items) {
    if (!item.path) continue;
    auto member = member_of(item, index_of(item), count);
    if (const auto* source = provenance(pool, item)) {
      member.filled_region = source->filled_region && member.filled_region;
      transfer_graph_attributes(*source, member, item.path == source->path);
    }
    output->members.push_back(std::move(member));
  }
  return output;
}

std::uint32_t placements(const std::vector<DrawItem>& items) {
  std::uint32_t count = 0;
  for (const auto& item : items) count = std::max(count, item.instance_index + 1);
  return count;
}

std::optional<GraphValue> packing(const Document& document, const GenerateModifierIntent& intent, const Uuid& node,
    const GraphGeometry& input, std::string& error) {
  // The graph has no stroke or effect envelope: filled members collide with their outline like
  // unstroked hierarchy paint, open members with their geometry bounds.
  auto items = items_of(input);
  std::optional<EvaluationWarning> warning;
  const auto key = "packing/" + node.text();
  auto cache = std::static_pointer_cast<PackingCache>(take_cache(key));
  if (!cache) cache = make_packing_cache();
  const auto packed = evaluate_packing(EvalContext{}, document, intent, intent.id, {}, items, warning, cache.get());
  return_cache(key, cache);
  if (packed.empty() && warning) { error = warning->detail; return {}; }
  return GraphValue{output_of(packed, input, [](const DrawItem& item) { return item.instance_index; }, placements(packed))};
}

std::optional<GraphValue> circle_packing(const Document& document, GenerateModifierIntent intent, const Uuid& node,
    const GraphGeometry& input, const GraphItemModifierInputs& sockets, double time_seconds, std::string& error) {
  // The Target socket stands in for the native Target Curve reference.
  GraphGeometry pool = input;
  const auto sources = items_of(input);
  std::vector<DrawItem> target;
  if (sockets.target) {
    pool.members.insert(pool.members.end(), sockets.target->members.begin(), sockets.target->members.end());
    for (std::size_t i = 0; i < sockets.target->members.size(); ++i)
      target.push_back(item_of(sockets.target->members[i], input.members.size() + i, 0));
  }
  // Native validation requires a UUIDv7-shaped reference; it names no document object.
  const Uuid reference{"00000000-0000-7000-8000-00000000c1a0"};
  // An unconnected Target draws nothing, like a missing Target Curve reference.
  if (target.empty()) return GraphValue{std::make_shared<const GraphGeometry>()};
  intent.circle_packing.target = target.empty() ? std::optional<Uuid>{} : std::optional<Uuid>{reference};
  const GeometryReferenceResolver geometry = [&](const Uuid& id) { return id == reference ? target : std::vector<DrawItem>{}; };
  std::optional<EvaluationWarning> warning;
  const auto key = "circle-packing/" + node.text();
  auto cache = std::static_pointer_cast<CirclePackingCache>(take_cache(key));
  const auto packed = evaluate_circle_packing(EvalContext{}, document, intent, intent.id, {}, sources, geometry, {},
      time_seconds, {}, warning, cache);
  return_cache(key, cache);
  if (packed.empty() && warning) { error = warning->detail; return {}; }
  return GraphValue{output_of(packed, pool, [](const DrawItem& item) { return item.instance_index; }, placements(packed))};
}

std::optional<GraphValue> morph(const Document& document, GenerateModifierIntent intent, const Uuid& node,
    const GraphGeometry& input, const GraphItemModifierInputs& sockets, std::string& error) {
  // Stop sockets stand in for the ordered source children.
  std::vector<const GraphGeometry*> stops{&input};
  for (const auto& stop : sockets.stops) if (stop && !stop->members.empty()) stops.push_back(stop.get());
  GraphGeometry pool;
  std::vector<DrawItem> items;
  intent.children.clear();
  for (std::size_t s = 0; s < stops.size(); ++s) {
    const Uuid root{"graph-morph-stop/" + std::to_string(s)};
    intent.children.push_back(root);
    auto stop_items = items_of(*stops[s]);
    for (auto& item : stop_items) {
      item.knife_piece_index += static_cast<std::uint32_t>(pool.members.size());
      item.instance_source_root = root;
      item.stroke.reset();
      items.push_back(std::move(item));
    }
    pool.members.insert(pool.members.end(), stops[s]->members.begin(), stops[s]->members.end());
  }
  std::optional<EvaluationWarning> warning;
  EvaluationMetrics metrics;
  const auto key = "morph/" + node.text();
  auto cache = std::static_pointer_cast<MorphCache>(take_cache(key));
  if (!cache) cache = make_morph_cache();
  const auto morphed = evaluate_morph(EvalContext{}, document, intent, intent.id, {}, items, *cache, metrics, warning, true);
  return_cache(key, cache);
  // The hierarchy falls back to showing its sources; the graph reports the reason instead.
  if (warning) { error = warning->detail; return {}; }
  std::uint32_t count = 0;
  for (const auto& item : morphed) count = std::max(count, item.member_count);
  return GraphValue{output_of(morphed, pool, [](const DrawItem& item) { return item.member_index; }, count)};
}
} // namespace

bool graph_item_modifier(GenerateModifierKind kind) noexcept {
  using G = GenerateModifierKind;
  return kind == G::halftone || kind == G::speed_lines || kind == G::point_loom || kind == G::packing ||
      kind == G::circle_packing || kind == G::morph;
}

std::optional<GraphValue> evaluate_graph_item_modifier(const Document& document, const GenerateModifierIntent& intent,
    const Uuid& node, const GraphGeometry& input, const GraphItemModifierInputs& sockets, double time_seconds,
    const GeometryEvaluationContext& context, std::string& error) {
  switch (intent.kind) {
    case GenerateModifierKind::halftone: return evaluate_graph_halftone(document, intent, node, input, sockets, time_seconds, error);
    case GenerateModifierKind::speed_lines: return evaluate_graph_speed_lines(document, intent, input, time_seconds, context, error);
    case GenerateModifierKind::point_loom: return evaluate_graph_point_loom(intent, input, context, error);
    case GenerateModifierKind::packing: return packing(document, intent, node, input, error);
    case GenerateModifierKind::circle_packing: return circle_packing(document, intent, node, input, sockets, time_seconds, error);
    case GenerateModifierKind::morph: return morph(document, intent, node, input, sockets, error);
    default: error = "Modifier settings are invalid."; return {};
  }
}
} // namespace vecto::core
