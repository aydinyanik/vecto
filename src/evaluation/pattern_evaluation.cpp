#include "pattern_evaluation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include <algorithm>

namespace vecto::core {
namespace {

bool descends_from(const Document& document, Uuid id, const Uuid& root) {
  for (std::optional<Uuid> cursor{std::move(id)}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}
// The Pattern's direct child owning `id`, or empty when `id` lies outside it.
Uuid direct_child(const Document& document, const Uuid& id, const Uuid& pattern) {
  for (std::optional<Uuid> cursor{id}; cursor;) {
    const auto parent = document.parent_of(*cursor);
    if (parent && *parent == pattern) return *cursor;
    cursor = parent;
  }
  return {};
}
Uuid member_child(const Document& document, const DrawItem& item, const Uuid& pattern) {
  auto child = direct_child(document, item.owner, pattern);
  if (child.empty() && !item.source.empty()) child = direct_child(document, item.source, pattern);
  return child;
}
std::vector<Point> quad(AffineTransform matrix, Rect r) {
  return {transform_point(matrix, {r.x, r.y}), transform_point(matrix, {r.x + r.width, r.y}),
          transform_point(matrix, {r.x + r.width, r.y + r.height}), transform_point(matrix, {r.x, r.y + r.height})};
}
Rect polygon_bounds(const std::vector<Point>& points) {
  if (points.empty()) return {};
  double x0 = points.front().x, y0 = points.front().y, x1 = x0, y1 = y0;
  for (const auto& p : points) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
  return {x0, y0, x1 - x0, y1 - y0};
}
bool same_layer(const EvaluatedScene& left, const EvaluatedScene& right) {
  return left.paint_scopes == right.paint_scopes &&
      std::ranges::equal(left.items.view(), right.items.view(), same_draw_item);
}

} // namespace

void bind_pattern_materials(EvaluatedScene& scene) {
  std::unordered_map<Uuid, std::shared_ptr<const EvaluatedPatternTile>> tiles;
  for (const auto& scope : scene.paint_scopes) if (scope.pattern) tiles.emplace(scope.owner, scope.pattern);
  const auto tile_for = [&](const EvaluatedAppearanceEntry& entry) -> std::shared_ptr<const EvaluatedPatternTile> {
    if (entry.material.type != FillMaterialType::pattern || !entry.material.pattern_source) return nullptr;
    const auto found = tiles.find(*entry.material.pattern_source);
    return found == tiles.end() ? nullptr : found->second;
  };
  const auto stale = [&](const EvaluatedAppearanceEntry& entry) { return entry.pattern_tile != tile_for(entry); };
  // A Stroke FX with a Pattern fill repeats the same evaluated tile.
  const auto effect_tile = [&](const EvaluatedEffect& effect) -> std::shared_ptr<const EvaluatedPatternTile> {
    if (effect.type != EffectType::stroke || effect.stroke.fill != StrokeFxFill::pattern || !effect.texture_source)
      return nullptr;
    const auto found = tiles.find(*effect.texture_source);
    return found == tiles.end() ? nullptr : found->second;
  };
  const auto stale_effect = [&](const EvaluatedEffect& effect) { return effect.stroke_pattern != effect_tile(effect); };
  const auto stale_style = [&](const EvaluatedStyleProgram& style) {
    return std::ranges::any_of(style.entries.view(), stale) || std::ranges::any_of(style.effects, stale_effect);
  };
  const auto& view = scene.items.view();
  for (std::size_t index = 0; index < view.size(); ++index) {
    const auto& item = view[index];
    const bool base = std::ranges::any_of(item.appearance_program.view(), stale);
    const bool styled = std::ranges::any_of(item.style_program.view(), stale_style);
    if (!base && !styled) continue;
    auto& target = scene.items.edit()[index];
    if (base) for (auto& entry : target.appearance_program) entry.pattern_tile = tile_for(entry);
    if (styled) for (auto& style : target.style_program) {
      if (!stale_style(style)) continue;
      if (std::ranges::any_of(style.entries.view(), stale))
        for (auto& entry : style.entries) entry.pattern_tile = tile_for(entry);
      for (auto& effect : style.effects) effect.stroke_pattern = effect_tile(effect);
    }
  }
}

bool document_has_patterns(const Document& document) noexcept {
  return std::ranges::any_of(document.groups(), [](const GroupIntent& group) { return group.pattern.has_value(); });
}

void append_pattern_scopes(const Document& document, EvaluatedScene& scene,
                           const std::unordered_map<Uuid, std::size_t>& order) {
  const auto& items = scene.items.view();
  for (const auto& group : document.groups()) {
    // A bypassed Pattern reveals its children as one plain tile.
    if (!group.pattern || !group.enabled) continue;
    const auto member = [&](const DrawItem& item) {
      return descends_from(document, item.owner, group.id) ||
          (!item.source.empty() && descends_from(document, item.source, group.id));
    };
    const auto first = std::ranges::find_if(items, member);
    if (first == items.end()) continue;
    const auto begin = static_cast<std::size_t>(first - items.begin());
    auto end = begin + 1;
    while (end < items.size() && member(items[end])) ++end;
    EvaluatedPaintScope scope;
    scope.owner = group.id; scope.begin = begin; scope.end = end;
    const auto at = order.find(group.id);
    scope.order = (at == order.end() ? 0 : at->second) + 2;
    auto tile = std::make_shared<EvaluatedPatternTile>();
    tile->owner = group.id; tile->settings = *group.pattern;
    scope.pattern = std::move(tile);
    scene.paint_scopes.push_back(std::move(scope));
  }
}

void finish_pattern_scope(const Document& document, EvaluatedScene& scene, std::size_t index,
                          const EvaluatedScene* previous) {
  auto& scope = scene.paint_scopes[index];
  const auto& items = scene.items.view();
  EvaluatedPatternTile tile;
  tile.owner = scope.owner; tile.settings = scope.pattern->settings;
  tile.basis = pattern_lattice_basis(tile.settings);
  // The evaluated cell frame carries the Pattern's evaluated (animated, laid out) matrix.
  const Rect cell{-tile.settings.width * .5, -tile.settings.height * .5, tile.settings.width, tile.settings.height};
  const auto proxy = std::ranges::find_if(scene.manipulation_proxies, [&](const ManipulationProxy& p) {
    return p.owner == scope.owner && p.local_bounds == cell;
  });
  tile.pattern_to_world = proxy != scene.manipulation_proxies.end() ? proxy->world_matrix
      : document.world_matrix(scope.owner).value_or(AffineTransform{});
  const auto local = inverse(tile.pattern_to_world);
  if (!local) { scope.pattern.reset(); return; }
  // Per direct child, bottom first; outer (Pattern and ancestor) isolation applies outside.
  std::optional<Rect> content;
  const auto board_id = items[scope.begin].artboard_owner;
  for (auto begin = scope.begin; begin < scope.end;) {
    const auto child = member_child(document, items[begin], scope.owner);
    auto end = begin + 1;
    while (end < scope.end && member_child(document, items[end], scope.owner) == child) ++end;
    auto layer = std::make_shared<EvaluatedScene>();
    layer->quality = scene.quality;
    layer->paint_identity = std::make_shared<const std::uint8_t>(0);
    layer->full_redraw = false;
    auto& copies = layer->items.edit();
    copies.assign(items.begin() + std::ptrdiff_t(begin), items.begin() + std::ptrdiff_t(end));
    for (auto& item : copies) {
      std::erase_if(item.composite_scopes, [&](const ObjectCompositeScope& composite) {
        return descends_from(document, scope.owner, composite.object);
      });
      const auto bounds = transformed_bounds(item.visual_bounds, *local);
      if (!item.visual_bounds.empty()) content = content ? united(*content, bounds) : bounds;
    }
    for (std::size_t nested = index + 1; nested < scene.paint_scopes.size(); ++nested) {
      auto copy = scene.paint_scopes[nested];
      if (copy.begin >= scope.end) break;
      if (copy.begin < begin || copy.end > end) continue;
      const auto bounds = transformed_bounds(copy.visual_bounds, *local);
      content = content ? united(*content, bounds) : bounds;
      copy.begin -= begin; copy.end -= begin;
      layer->paint_scopes.push_back(std::move(copy));
    }
    // An unbounded board: wrapped copies may lie anywhere around the tile.
    constexpr double reach = 1.0e6;
    EvaluatedArtboard board;
    board.id = board_id;
    board.width = board.height = 2 * reach;
    board.transform.position = {-reach, -reach};
    board.color = Color{0, 0, 0, 0};
    board.world_bounds = {-reach, -reach, 2 * reach, 2 * reach};
    layer->artboards.push_back(board);
    layer->artboard_bounds = board.world_bounds;
    layer->artboard_width = layer->artboard_height = 2 * reach;
    layer->artboard_transform = board.transform;
    layer->artboard_color = board.color;
    tile.layers.push_back(std::move(layer));
    begin = end;
  }
  tile.content_bounds = content.value_or(Rect{});
  switch (tile.settings.output) {
    case PatternOutput::fill_artboard: {
      const auto board = std::ranges::find(scene.artboards, board_id, &EvaluatedArtboard::id);
      if (board != scene.artboards.end()) tile.region.assign(board->world_quad.begin(), board->world_quad.end());
      break;
    }
    case PatternOutput::columns_rows:
      tile.region = quad(tile.pattern_to_world, {cell.x, cell.y, cell.width * tile.settings.columns,
                                                 cell.height * tile.settings.rows});
      break;
    case PatternOutput::single_tile: tile.region = quad(tile.pattern_to_world, cell); break;
    case PatternOutput::hidden: break;
  }
  const auto bounds = tile.region.empty() ? transformed_bounds(cell, tile.pattern_to_world) : polygon_bounds(tile.region);
  scope.input_bounds = scope.visual_bounds = bounds;
  if (previous)
    for (const auto& old : previous->paint_scopes) {
      if (!old.pattern || old.owner != scope.owner) continue;
      const auto& p = *old.pattern;
      if (p.settings == tile.settings && p.pattern_to_world == tile.pattern_to_world && p.region == tile.region &&
          p.content_bounds == tile.content_bounds && p.layers.size() == tile.layers.size() &&
          std::ranges::equal(p.layers, tile.layers, [](const auto& a, const auto& b) { return same_layer(*a, *b); })) {
        scope.pattern = old.pattern;
        return;
      }
    }
  scope.pattern = std::make_shared<const EvaluatedPatternTile>(std::move(tile));
}

} // namespace vecto::core
