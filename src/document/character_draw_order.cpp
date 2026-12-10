// GAME-035: Draw Order of the parts of a defined character (character_draw_order.hpp).
#include "vecto/core/character_draw_order.hpp"

#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/part_draw_order.hpp"

#include <numeric>

namespace vecto::core {
namespace {

// A Group drawn as one image, as the export plans it (game_character_plan.cpp special_container).
bool drawn_as_one(const GroupIntent& group) noexcept {
  return group.layout || group.filter_layer || group.recording || group.perspective || group.pattern ||
      group.live_paint || group.editorial || group.composition || group.alembic || group.alembic_proxy ||
      group.gltf_proxy || group.dimension || group.selection_object;
}

// Kinds that draw nothing of their own in a character (the export leaves them out).
bool never_a_part(NodeKind kind) noexcept {
  using enum NodeKind;
  switch (kind) {
    case bend:
    case physics_constraint:
    case physics_force:
    case mask:
    case effector:
    case field:
    case material:
    case background:
    case spline_3d:
    case point_cloud:
    case parametric_3d:
      return true;
    default:
      return false;
  }
}

// Adds the parts at or inside `id` and the moves of the objects there, each move before the
// moves inside its block, so outer objects move first.
void walk(const Document& document, const Uuid& id, CharacterDrawOrder& plan) {
  const bool part = draw_order_part(document, id);
  if (!part && !draw_order_container(document, id)) return;
  const auto first = static_cast<std::uint32_t>(plan.parts.size());
  const auto at = plan.moves.size();
  if (part) {
    plan.parts.push_back(id);
  } else if (const auto* children = document.children_of(id)) {
    for (const auto& child : *children) walk(document, child, plan);
  }
  const auto* object = document.object_of(id);
  const auto count = static_cast<std::uint32_t>(plan.parts.size()) - first;
  if (object && object->draw_order != 0 && count > 0)
    plan.moves.insert(plan.moves.begin() + static_cast<std::ptrdiff_t>(at),
                      CharacterDrawOrderMove{id, first, count, object->draw_order});
}

}  // namespace

bool draw_order_container(const Document& document, const Uuid& id) noexcept {
  const auto* group = document.find_group(id);
  return group && !group->camera && !group->particles_3d && !group->drawing_sheet && !drawn_as_one(*group);
}

bool draw_order_part(const Document& document, const Uuid& id) noexcept {
  if (const auto* group = document.find_group(id))
    return !group->camera && !group->particles_3d && (group->drawing_sheet || drawn_as_one(*group));
  const auto kind = document.node_kind(id);
  return kind && !never_a_part(*kind);
}

const CharacterDefinition* draw_order_character(const Document& document, const Uuid& object) {
  if (document.characters.all().empty()) return nullptr;
  if (!draw_order_part(document, object) && !draw_order_container(document, object)) return nullptr;
  // The outermost definition above `object`, with only containers on the way.
  const CharacterDefinition* found = nullptr;
  bool containers = true;
  for (auto at = document.parent_of(object); at; at = document.parent_of(*at)) {
    if (const auto* definition = document.characters.find(*at)) {
      if (containers && draw_order_container(document, *at)) found = definition;
      else if (containers) return found;
    }
    containers = containers && draw_order_container(document, *at);
  }
  return found;
}

CharacterDrawOrder character_draw_order(const Document& document, const Uuid& root) {
  CharacterDrawOrder plan;
  if (const auto* children = document.children_of(root))
    for (const auto& child : *children) walk(document, child, plan);
  return plan;
}

std::vector<std::uint32_t> character_part_order(const CharacterDrawOrder& plan) {
  std::vector<std::uint32_t> order(plan.parts.size());
  std::iota(order.begin(), order.end(), std::uint32_t{});
  if (plan.moves.empty()) return order;
  std::vector<PartDrawOrderMove> moves;
  moves.reserve(plan.moves.size());
  for (const auto& move : plan.moves) moves.push_back({move.first, move.count, move.offset});
  std::vector<std::uint32_t> scratch(order.size());
  part_draw_order(moves, order, scratch);
  return order;
}

}  // namespace vecto::core
