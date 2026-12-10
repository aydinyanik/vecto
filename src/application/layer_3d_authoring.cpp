#include "layer_3d_authoring.hpp"

#include "document/layer_3d_document.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/reference_animation.hpp"
#include <unordered_set>

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
// Reference traversal starts at the selected source, never at its authored ancestors.
// Disabled reference tracks are possible future sources and require ownership now.
template<class Visitor>
void visit_roles(const Document& document, const Uuid& root, Visitor&& visit,
                 std::unordered_set<Uuid>& visiting) {
  if (document.layers_3d.find(root) || !visiting.insert(root).second) return;
  const auto* image = document.raster.find_image(root);
  if (document.solids.solid(root) || document.planes.plane(root) || document.area_lights.area_light(root) ||
      (image && (image->gltf || image->splat))) visit(root);
  if (const auto* children = document.children_of(root))
    for (const auto& child : *children) visit_roles(document, child, visit, visiting);
  if (const auto* instance = document.find_instance(root)) {
    visit_roles(document, instance->source, visit, visiting);
    if (const auto* track = document.find_base_animation_track(root, kInstanceSource))
      for (const auto& key : track->keys)
        if (const auto* source = std::get_if<std::string>(&key.value); source && is_uuid_v7(*source))
          visit_roles(document, Uuid{*source}, visit, visiting);
  }
  visiting.erase(root);
}
bool contains_unowned_role(const Document& document, const Uuid& root) {
  if (enclosing_layer_3d(document, root)) return false;
  bool found{};
  std::unordered_set<Uuid> visiting;
  visit_roles(document, root, [&](const Uuid&) { found = true; }, visiting);
  return found;
}
} // namespace

std::optional<Uuid> sole_artboard_layer(const Document& document, const Uuid& artboard) {
  std::optional<Uuid> result;
  for (const auto& layer : document.layers_3d.all()) {
    const auto* board = document.owning_artboard(layer.owner);
    if (!board || board->id != artboard) continue;
    if (result) return std::nullopt;
    result = layer.owner;
  }
  return result;
}

Uuid create_artboard_layer_3d(Document& candidate, const Uuid& artboard) {
  const auto* board = candidate.find_artboard(artboard);
  if (!board) return {};
  Document staged = candidate;
  const auto owner = staged.create_group({artboard, std::nullopt, board->children.size()}, {}, "3D Layer");
  if (owner.empty()) return {};
  // As Create › 3D Layer makes it: Normal blend (a layer is an isolated composite) and default settings.
  auto group = *staged.find_group(owner);
  group.blend_mode = BlendMode::normal;
  Layer3DIntent settings;
  settings.owner = owner;
  if (!staged.replace_group(owner, std::move(group)) || !staged.layers_3d.set(settings)) return {};
  candidate = std::move(staged);
  return owner;
}

namespace {
std::optional<Uuid> previous_layer(const Document& before, const Document& candidate,
                                 std::span<const Uuid> roots, std::span<const Uuid> origins) {
  std::optional<Uuid> common;
  bool seen{}, different{};
  for (std::size_t i = 0; i < roots.size(); ++i) {
    const auto origin = origins.empty() ? roots[i] : origins[i];
    const auto& source = before.contains_node(origin) ? before : candidate;
    std::unordered_set<Uuid> visiting;
    visit_roles(source, origin, [&](const Uuid& role) {
      const auto layer = enclosing_layer_3d(before, role);
      if (seen && common != layer) different = true;
      if (!seen) common = layer;
      seen = true;
    }, visiting);
  }
  return different ? std::nullopt : common;
}
}  // namespace

Layer3DNormalizationPlan plan_layer_3d_normalization(
    const Document& before, const Document& candidate, std::span<const Uuid> affected_roots,
    Layer3DNormalizationPolicy policy, std::span<const Uuid> source_roots, const EvaluatedScene* scene) {
  Layer3DNormalizationPlan plan;
  plan.before = std::make_shared<Document>(before);
  auto roots = candidate.hierarchy_roots(std::vector<Uuid>(affected_roots.begin(), affected_roots.end()));
  std::erase_if(roots, [&](const Uuid& root) { return !contains_unowned_role(candidate, root); });
  for (const auto& root : roots) {
    const auto* board = candidate.owning_artboard(root);
    if (!board) { plan.diagnostic = "3D participants have no owning artboard"; return plan; }
    auto wrapper = plan.wrappers.end();
    if (policy == Layer3DNormalizationPolicy::target_layer)
      wrapper = std::ranges::find(plan.wrappers, board->id, &Layer3DWrapperPlan::artboard);
    if (wrapper == plan.wrappers.end()) {
      Layer3DWrapperPlan value;
      if (policy == Layer3DNormalizationPolicy::target_layer)
        value.existing_layer = sole_artboard_layer(candidate, board->id);
      value.artboard = board->id; value.parent = candidate.parent_of(root);
      const auto* siblings = value.parent ? candidate.children_of(*value.parent) : &board->children;
      value.index = static_cast<std::size_t>(std::ranges::find(*siblings, root) - siblings->begin());
      value.transform = *candidate.transform_of(root);
      plan.wrappers.push_back(std::move(value));
      wrapper = std::prev(plan.wrappers.end());
    }
    wrapper->roots.push_back(root);
  }
  for (auto& wrapper : plan.wrappers) {
    if (wrapper.existing_layer) continue;
    std::vector<Uuid> origins;
    for (const auto& root : wrapper.roots) {
      const auto found = std::ranges::find(affected_roots, root);
      const auto index = static_cast<std::size_t>(found - affected_roots.begin());
      origins.push_back(index < source_roots.size() ? source_roots[index] : root);
    }
    wrapper.settings_source = previous_layer(before, candidate, wrapper.roots, origins);
    const auto* board = candidate.find_artboard(wrapper.artboard);
    const auto* siblings = wrapper.parent ? candidate.children_of(*wrapper.parent) : &board->children;
    for (const auto& root : wrapper.roots)
      if (const auto found = std::ranges::find(*siblings, root); found != siblings->end())
        wrapper.index = std::min(wrapper.index, static_cast<std::size_t>(found - siblings->begin()));
    if (wrapper.roots.size() == 1) continue;
    wrapper.transform = {};
    std::optional<Rect> bounds;
    if (scene) for (const auto& item : scene->items) {
      auto id = std::optional{item.owner};
      while (id && std::ranges::find(wrapper.roots, *id) == wrapper.roots.end()) id = candidate.parent_of(*id);
      if (id) bounds = bounds ? united(*bounds, item.transformed_bounds) : item.transformed_bounds;
    }
    const auto world = wrapper.parent ? candidate.world_matrix(*wrapper.parent) : std::optional{affine_from(board->transform)};
    const auto inverse_parent = world ? inverse(*world) : std::nullopt;
    if (!inverse_parent) { plan.diagnostic = "3D Layer wrapper parent transform is singular"; return plan; }
    if (bounds) wrapper.transform.position = transform_point(*inverse_parent,
        {bounds->x + bounds->width * .5, bounds->y + bounds->height * .5});
  }
  return plan;
}

Layer3DAuthoring::Layer3DAuthoring(HierarchyCommands& hierarchy) noexcept : hierarchy_(hierarchy) {}

ActionResult Layer3DAuthoring::preflight(const Document&, const Document& candidate) {
  std::string error;
  if (!valid_layer_3d_scene_intent(candidate, &error)) return {false, std::move(error)};
  return {true, {}};
}

ActionResult Layer3DAuthoring::apply(Document& candidate, const Layer3DNormalizationPlan& plan) {
  if (!plan.diagnostic.empty()) return {false, plan.diagnostic};
  Document staged = candidate;
  for (auto iterator = plan.wrappers.rbegin(); iterator != plan.wrappers.rend(); ++iterator) {
    const auto& wrapper = *iterator;
    auto owner = wrapper.existing_layer.value_or(Uuid{});
    if (!wrapper.existing_layer) {
      owner = staged.create_group({wrapper.artboard, wrapper.parent, wrapper.index}, wrapper.transform, "3D Layer");
      if (owner.empty()) return {false, "3D Layer creation failed atomically"};
      Layer3DIntent settings;
      settings.owner = owner;
      if (!staged.layers_3d.set(settings)) return {false, "3D Layer settings are invalid"};
      if (wrapper.settings_source &&
          !copy_layer_3d_intent_and_tracks(*plan.before, staged, *wrapper.settings_source, owner))
        return {false, "3D Layer settings and animation could not be retained"};
    }
    const HierarchyTarget target{wrapper.artboard, owner, staged.children_of(owner)->size()};
    if (!hierarchy_.stage_hierarchy_move(staged, wrapper.roots, target, !wrapper.existing_layer))
      return {false, "3D Layer parenting was cancelled or rejected"};
  }
  if (const auto result = preflight(*plan.before, staged); !result.ok) return result;
  candidate = std::move(staged);
  return {true, {}};
}
}  // namespace vecto::core
