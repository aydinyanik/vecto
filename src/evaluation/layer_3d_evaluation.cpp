#include "layer_3d_evaluation.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "filter_layer_scope.hpp"
#include "layer_3d_revisions.hpp"
#include "layer_3d_occurrences.hpp"

#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/spatial_scene.hpp"

#include <algorithm>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
using Op = Layer3DPaintOperation;
using Kind = Layer3DParticipantKind;
using ParticipantIndex = std::unordered_map<Layer3DParticipantId, std::size_t, Layer3DParticipantIdHash>;

void pair_events(std::vector<Layer3DPaintCommand>& program) {
  std::vector<std::size_t> stack;
  for (std::size_t i = 0; i < program.size(); ++i) {
    if (program[i].operation == Op::enter_scope) stack.push_back(i);
    else if (program[i].operation == Op::leave_scope) {
      if (stack.empty() || program[stack.back()].index != program[i].index)
        throw std::logic_error("Unbalanced evaluated 3D Layer scope");
      program[i].matching = stack.back();
      program[stack.back()].matching = i;
      stack.pop_back();
    }
  }
  if (!stack.empty()) throw std::logic_error("Unclosed evaluated 3D Layer scope");
}

SpatialMatrix item_placement(const Document& document, const DrawItem& item) {
  if (const auto placement = evaluated_item_placement(document, item)) return *placement;
  return SpatialMatrix{};
}

void add_participant(Layer3DScope& layer, Layer3DParticipant participant, ParticipantIndex* index = nullptr) {
  if (index) {
    const auto [found, added] = index->try_emplace(participant.id, layer.participants.size());
    if (added) layer.participants.push_back(std::move(participant));
    else {
      auto& items = layer.participants[found->second].items;
      items.insert(items.end(), participant.items.begin(), participant.items.end());
    }
    return;
  }
  const auto found = std::ranges::find(layer.participants, participant.id, &Layer3DParticipant::id);
  if (found == layer.participants.end()) layer.participants.push_back(std::move(participant));
  else found->items.insert(found->items.end(), participant.items.begin(), participant.items.end());
}

void make_regions(const EvaluatedScene& scene, Layer3DScope& layer) {
  std::unordered_map<std::size_t, std::size_t> owners;
  for (std::size_t p = 0; p < layer.participants.size(); ++p)
    for (const auto item : layer.participants[p].items) owners.emplace(item, p);
  auto original = std::move(layer.body_program);
  std::vector<std::size_t> scopes;
  std::optional<std::size_t> run;
  const auto flush = [&] { run.reset(); };
  // Opens the spatial run at the current program position: its region and replace_region.
  const auto open_run = [&] {
    run = layer.regions.size();
    Layer3DRegion region;
    region.id = {layer.key, 0, *run};
    region.kind = Layer3DRegionKind::spatial;
    region.key.kind = region.kind;
    for (const auto index : scopes) {
      const auto& scope = scene.paint_scopes[index];
      region.key.scopes.push_back({scope.owner,
          scope.occurrence, scope.filter_layer});
    }
    region.receiver_prefix = {scopes.empty() ? kLayer3DNoIndex : scopes.back(), layer.body_program.size(), 0};
    layer.regions.push_back(std::move(region));
    layer.body_program.push_back({Op::replace_region, *run});
  };
  // Makes `participant_index` a primary participant of the open run's region, once.
  const auto join_run = [&](std::size_t participant_index) {
    auto& participant = layer.participants[participant_index];
    if (participant.primary_region) return;
    participant.primary_region = *run;
    layer.regions[*run].primary_participants.push_back(participant_index);
    layer.regions[*run].key.participants.push_back(participant.id);
  };
  // The participant of a system whose Object particles the path tracer renders (8.7).
  const auto traced_system = [&](const Layer3DPaintCommand& draw) -> std::optional<std::size_t> {
    if (draw.operation != Op::draw_particles || !draw.particles) return std::nullopt;
    for (std::size_t p = 0; p < layer.participants.size(); ++p) {
      const auto& id = layer.participants[p].id;
      if (id.kind == Kind::particle_objects && id.intent_owner == draw.particles->owner) return p;
    }
    return std::nullopt;
  };
  for (std::size_t at = 0; at < original.size(); ++at) {
    const auto& command = original[at];
    // A system in its own paint scope: that scope and its draw are one unit.
    const bool unit = command.operation == Op::enter_scope && at + 2 < original.size() &&
        original[at + 1].operation == Op::draw_particles && original[at + 2].operation == Op::leave_scope &&
        original[at + 2].index == command.index;
    // Object particles are traced geometry: their system opens a spatial run when none is open
    // and is a primary participant of its region, like a solid.
    if (const auto traced = traced_system(unit ? original[at + 1] : command)) {
      if (!run) open_run();
      join_run(*traced);
    }
    // A 3D Particle System, bare or in its own paint scope, joins the open spatial run instead of
    // splitting it: it stays next to the run's region, so the body merges the system with all of
    // the run's surfaces by depth (particles-3d-gltf.md 4.1).
    if (run && unit) {
      for (std::size_t k = at; k < at + 3; ++k) layer.body_program.push_back(original[k]);
      at += 2;
      continue;
    }
    const auto found = command.operation == Op::draw_item ? owners.find(command.index) : owners.end();
    // The builder's raw receiver marker carries a participant index. finish()
    // replaces it with a real region index in the immutable paint program.
    const bool receiver = command.operation == Op::replace_region;
    const bool spatial = receiver || (found != owners.end() &&
        (layer.participants[found->second].id.kind == Kind::solid ||
         layer.participants[found->second].id.kind == Kind::gltf_mesh || scene.items[command.index].spatial_card));
    if (!spatial) {
      if (command.operation != Op::draw_particles) flush();
      if (command.operation == Op::enter_scope) scopes.push_back(command.index);
      else if (command.operation == Op::leave_scope) scopes.pop_back();
      layer.body_program.push_back(command);
      continue;
    }
    if (!run) open_run();
    join_run(receiver ? command.index : found->second);
    auto& region = layer.regions[*run];
    if (receiver) continue;
    region.original_items.push_back(command.index);
    const auto bounds = scene.items[command.index].spatial_card
        ? scene.items[command.index].spatial_card->source_visual_bounds : scene.items[command.index].visual_bounds;
    region.source_bounds = region.original_items.size() == 1 ? bounds : united(region.source_bounds, bounds);
  }
  pair_events(layer.body_program);
}
}  // namespace

void Layer3DPublicationBuilder::enter_layer(Layer3DScope layer) {
  const auto index = scene_.layers.size();
  if (!stack_.empty()) layer.parent_layer = scene_.layers[stack_.back()].key;
  append_paint_event({Op::draw_layer, index});
  scene_.layers.push_back(std::move(layer)); stack_.push_back(index);
  participant_indices_.emplace_back();
}
void Layer3DPublicationBuilder::append_participant(Layer3DParticipant participant) {
  if (stack_.empty()) throw std::logic_error("3D participant outside a layer");
  add_participant(scene_.layers[stack_.back()], std::move(participant), &participant_indices_[stack_.back()]);
}
void Layer3DPublicationBuilder::append_paint_event(Layer3DPaintCommand command) {
  (stack_.empty() ? scene_.outer_program : scene_.layers[stack_.back()].body_program).push_back(command);
}
void Layer3DPublicationBuilder::leave_layer() {
  if (stack_.empty()) throw std::logic_error("3D layer stack underflow");
  stack_.pop_back();
}
std::shared_ptr<const Layer3DScene> Layer3DPublicationBuilder::finish(
    const EvaluatedScene& scene, const Layer3DSupportReport& support) {
  if (!stack_.empty()) throw std::logic_error("Unclosed evaluated 3D layer");
  scene_.support = support;
  pair_events(scene_.outer_program);
  for (auto& layer : scene_.layers) {
    scene_.support.instanced |= !layer.key.occurrence.expansion_path.empty();
    make_regions(scene, layer);
  }
  return std::make_shared<const Layer3DScene>(std::move(scene_));
}

namespace {
struct ScopeIdentity final {
  Uuid owner;
  SolidFrameOccurrence occurrence;
  bool filter{};
  friend bool operator==(const ScopeIdentity&, const ScopeIdentity&) = default;
};
struct ScopeHash final {
  std::size_t operator()(const ScopeIdentity& key) const noexcept {
    return SolidFrameOccurrenceHash{}(key.occurrence) ^ key.owner.handle() ^ std::size_t(key.filter);
  }
};
using ScopeIndex = std::unordered_map<ScopeIdentity, std::size_t, ScopeHash>;
SolidFrameOccurrence scope_occurrence(Uuid node, std::span<const OccurrenceExpansion> path) {
  return make_frame_occurrence({}, node, {}, {}, 0, 0, false, {}, path);
}
// Each expansion admits only its selected source subtree. Omitted authored
// ancestors are never imported into an evaluated placement.
std::vector<ScopeIdentity> context_path(const Document& document, Uuid node,
                                      const OccurrenceExpansionPath& expansion) {
  std::vector<ScopeIdentity> result;
  auto path = expansion;
  for (;;) {
    const auto stop = path.empty() ? Uuid{} : path.back().source_root;
    std::unordered_set<Uuid> visited;
    for (auto cursor = std::optional{node}; cursor && visited.insert(*cursor).second; cursor = document.parent_of(*cursor)) {
      result.push_back({*cursor, scope_occurrence(*cursor, path), false});
      if (*cursor == stop) break;
    }
    if (path.empty()) break;
    node = path.back().owner; path.pop_back();
  }
  std::ranges::reverse(result);
  return result;
}
bool needs_scope(const Document& document, Uuid node) {
  const auto* object = document.object_of(node);
  return object && (document.layers_3d.find(node) || (document.find_group(node) && document.find_group(node)->particles_3d) || object->opacity != 1 ||
      (document.find_group(node) && object->blend_mode == BlendMode::normal) ||
      (object->blend_mode != BlendMode::normal && object->blend_mode != BlendMode::pass_through));
}
ScopeIndex scope_index(const EvaluatedScene& scene) {
  ScopeIndex index;
  for (std::size_t i = 0; i < scene.paint_scopes.size(); ++i) {
    const auto& scope = scene.paint_scopes[i];
    index.emplace(ScopeIdentity{scope.owner, scope.occurrence, scope.filter_layer}, i);
  }
  return index;
}
}  // namespace

void prepare_layer_3d_scopes(const Document& document, EvaluatedScene& scene) {
  // Plain draw_item records carry no 3D context: ordinary 2D scenes keep their
  // item composite scopes (and Filter Layer scopes) unchanged.
  const bool layer_records = std::ranges::any_of(scene.occurrences, [](const auto& record) {
    if (const auto* paint = std::get_if<Layer3DPaintCommand>(&record); paint && paint->particles) return true;
    return std::holds_alternative<EvaluatedLayerBoundary>(record) ||
        std::holds_alternative<EvaluatedParticipant>(record);
  });
  if (document.layers_3d.all().empty() && !layer_records) return;
  const auto order = paint_scope_ranks(document);
  // Filter evaluation supplies filter programs; ordered occurrence records supply
  // boundaries, source provenance and zero-item isolation.
  std::erase_if(scene.paint_scopes, [](const auto& scope) { return !scope.filter_layer; });
  for (auto& scope : scene.paint_scopes) {
    auto path = scope.begin < scene.items.size() ? scene.items[scope.begin].expansion_path : OccurrenceExpansionPath{};
    scope.occurrence = scope_occurrence(scope.owner, path);
  }
  auto index = scope_index(scene);
  const auto ensure = [&](const ScopeIdentity& id, std::size_t begin, std::size_t end, std::size_t order,
                          const ObjectCompositeScope* composite = nullptr) {
    if (const auto found = index.find(id); found != index.end()) {
      auto& scope = scene.paint_scopes[found->second];
      scope.begin = std::min(scope.begin, begin); scope.end = std::max(scope.end, end);
      scope.order = std::min(scope.order, order);
      return found->second;
    }
    EvaluatedPaintScope scope;
    scope.owner = id.owner; scope.occurrence = id.occurrence;
    scope.begin = begin; scope.end = end; scope.order = order;
    if (const auto* object = document.object_of(id.owner)) {
      scope.opacity = object->opacity; scope.blend_mode = object->blend_mode;
    }
    if (composite) {
      scope.opacity = composite->opacity; scope.blend_mode = composite->blend_mode;
      scope.clip = composite->clip; scope.clip_to_world = composite->clip_to_world; scope.shape_clip = composite->shape_clip;
    }
    const auto position = scene.paint_scopes.size();
    scene.paint_scopes.push_back(std::move(scope)); index.emplace(id, position); return position;
  };
  for (std::size_t i = 0; i < scene.items.size(); ++i) {
    const auto& item = scene.items[i];
    for (std::size_t depth = 0; depth < item.composite_scopes.size(); ++depth) {
      const auto& composite = item.composite_scopes[depth];
      const auto occurrence = scope_occurrence(composite.object, composite.occurrence.expansion_path);
      ensure({composite.object, occurrence, false}, i, i + 1, order.at(composite.object) + 1, &composite);
    }
  }
  struct BoundaryRange final { std::size_t record{}, begin{}; std::vector<std::size_t> scopes; };
  std::vector<BoundaryRange> stack;
  std::size_t cursor{};
  for (std::size_t r = 0; r < scene.occurrences.size(); ++r) {
    auto& record = scene.occurrences[r];
    if (const auto* paint = std::get_if<Layer3DPaintCommand>(&record)) {
      if (paint->particles) {
        for (const auto& id : context_path(document, paint->particles->owner, {}))
          if (needs_scope(document, id.owner)) ensure(id, cursor, cursor, order.at(id.owner) + 1);
      }
      if (paint->operation == Op::draw_item) cursor = std::min(scene.items.size(), paint->index + 1);
      continue;
    }
    if (std::holds_alternative<EvaluatedLayerEnd>(record)) {
      if (stack.empty()) throw std::logic_error("Unbalanced evaluated layer records");
      const auto range = std::move(stack.back()); stack.pop_back();
      for (const auto scope : range.scopes) scene.paint_scopes[scope].end = std::max(scene.paint_scopes[scope].end, cursor);
      continue;
    }
    auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record);
    const auto& context = boundary ? boundary->context : std::get<EvaluatedParticipant>(record).context;
    const auto path = context_path(document, context.intent_owner, context.occurrence.expansion_path);
    std::vector<std::size_t> scopes;
    for (std::size_t depth = 0; depth < path.size(); ++depth)
      if (needs_scope(document, path[depth].owner)) scopes.push_back(ensure(path[depth], cursor, cursor, order.at(path[depth].owner) + 1));
    if (boundary) {
      boundary->paint_scope = ensure({context.intent_owner, context.occurrence, false}, cursor, cursor, order.at(context.intent_owner) + 1);
      stack.push_back({r, cursor, std::move(scopes)});
    }
  }
  for (auto& scope : scene.paint_scopes) {
    if (scope.filter_layer) continue;
    std::optional<Rect> bounds;
    for (std::size_t i = scope.begin; i < scope.end; ++i) {
      const auto value = scene.items[i].visual_bounds;
      if (!value.empty()) bounds = bounds ? united(*bounds, value) : value;
    }
    for (const auto& record : scene.occurrences) {
      const auto* paint = std::get_if<Layer3DPaintCommand>(&record);
      if (!paint || !paint->particles) continue;
      for (auto node = std::optional{paint->particles->owner}; node; node = document.parent_of(*node)) {
        if (*node != scope.owner) continue;
        const auto& p = *paint->particles;
        const auto extent = transformed_bounds(Rect{0, 0, p.camera.width, p.camera.height}, p.board_to_world);
        bounds = bounds ? united(*bounds, extent) : extent; break;
      }
    }
    scope.input_bounds = scope.visual_bounds = bounds.value_or(Rect{});
  }
  // Keep renderer range ordering and repair the publication references after sort.
  std::ranges::stable_sort(scene.paint_scopes, [](const auto& left, const auto& right) {
    if (left.begin != right.begin) return left.begin < right.begin;
    if (left.end != right.end) return left.end > right.end;
    return left.order < right.order;
  });
  index = scope_index(scene);
  for (auto& record : scene.occurrences) if (auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record)) {
    boundary->paint_scope = index.at({boundary->context.intent_owner, boundary->context.occurrence, false});
    boundary->source_bounds = scene.paint_scopes[boundary->paint_scope].input_bounds;
  }
}

void publish_layer_3d_scene(const Document& document, EvaluatedScene& scene,
    const Layer3DSupportReport& support, const EvaluatedScene* previous) {
  const bool particles = std::ranges::any_of(scene.occurrences, [](const auto& record) {
    const auto* command = std::get_if<Layer3DPaintCommand>(&record);
    return command && command->particles;
  });
  if (!particles && document.layers_3d.all().empty() && !support.authored_layer_count && support.supported()) {
    scene.layers_3d.reset(); return;
  }
  const auto index = scope_index(scene);
  Layer3DPublicationBuilder builder;
  std::vector<std::size_t> scopes, bases;
  std::vector<ParticipantIndex> participants;
  const auto sync = [&](const std::vector<std::size_t>& desired) {
    const auto base = bases.empty() ? 0 : bases.back();
    std::size_t common = base;
    while (common < scopes.size() && common < desired.size() && scopes[common] == desired[common]) ++common;
    while (scopes.size() > common) { builder.append_paint_event({Op::leave_scope, scopes.back()}); scopes.pop_back(); }
    for (std::size_t i = common; i < desired.size(); ++i) {
      builder.append_paint_event({Op::enter_scope, desired[i]}); scopes.push_back(desired[i]);
    }
  };
  const auto path_for = [&](Uuid owner, const OccurrenceExpansionPath& expansion) {
    std::vector<std::size_t> result;
    for (auto id : context_path(document, owner, expansion)) {
      id.filter = true;
      if (const auto found = index.find(id); found != index.end()) result.push_back(found->second);
      id.filter = false;
      if (const auto found = index.find(id); found != index.end()) {
        const auto& scope = scene.paint_scopes[found->second];
        if (!scope.depth_ordered_card || document.layers_3d.find(scope.owner)) result.push_back(found->second);
      }
    }
    return result;
  };
  const auto append = [&](Layer3DParticipant value) {
    auto& map = participants.back();
    const auto [found, inserted] = map.try_emplace(value.id, map.size());
    (void)inserted;
    const auto participant = found->second;
    builder.append_participant(std::move(value));
    return participant;
  };
  for (const auto& record : scene.occurrences) {
    if (const auto* boundary = std::get_if<EvaluatedLayerBoundary>(&record)) {
      const auto& context = boundary->context;
      sync(path_for(context.intent_owner, context.occurrence.expansion_path));
      Layer3DScope layer;
      layer.key = {context.artboard, context.intent_owner, context.occurrence};
      layer.settings = boundary->settings; layer.boundary_scope = boundary->paint_scope;
      layer.source_bounds = boundary->source_bounds;
      if (const auto* board = document.find_artboard(context.artboard)) layer.camera = output_camera_view(document, *board);
      builder.enter_layer(std::move(layer)); bases.push_back(scopes.size()); participants.emplace_back();
    } else if (std::holds_alternative<EvaluatedLayerEnd>(record)) {
      if (bases.empty()) throw std::logic_error("Unbalanced layer publication");
      sync(std::vector<std::size_t>(scopes.begin(), scopes.begin() + static_cast<std::ptrdiff_t>(bases.back())));
      builder.leave_layer(); bases.pop_back(); participants.pop_back();
    } else if (const auto* participant = std::get_if<EvaluatedParticipant>(&record)) {
      if (participants.empty()) continue; // Invalid authoring is reported separately.
      const auto& context = participant->context;
      sync(path_for(context.intent_owner, context.occurrence.expansion_path));
      const auto p = append({{participant->kind, context.intent_owner, context.occurrence}, participant->items,
          context.artboard_from_local, {}});
      if (participant->kind == Kind::catcher) builder.append_paint_event({Op::replace_region, p});
    } else if (const auto* command = std::get_if<Layer3DPaintCommand>(&record)) {
      if (command->particles) {
        sync(path_for(command->particles->owner, {}));
        // Object particles are traced geometry: the system is a participant of its layer.
        if (!participants.empty() && std::ranges::any_of(command->particles->looks, particle_3d_object_look)) {
          const auto owner = command->particles->owner;
          append({{Kind::particle_objects, owner, scope_occurrence(owner, {})}, {}, SpatialMatrix{}, {}});
        }
        builder.append_paint_event(*command); continue;
      }
      if (command->operation != Op::draw_item || command->index >= scene.items.size()) continue;
      auto& item = scene.items[command->index];
      const auto owner = item.source.empty() ? item.owner : item.source;
      if (item.image_pixels && enclosing_layer_3d(document,owner) && !gltf_frame_paints_meshes(*item.image_pixels))
        item.paint_visible=false;
      if (!item.paint_visible) continue;
      sync(path_for(owner, item.expansion_path));
      if (!participants.empty()) {
        const auto* solid = item_solid(document, item);
        const bool filled = solid && traced_solid_fill(item);
        const bool gltf=item.image_pixels && dynamic_cast<const GltfFrame*>(item.image_pixels->external.get());
        append({{filled ? Kind::solid : gltf ? Kind::gltf_mesh : Kind::artwork, filled ? solid->owner : owner,
            make_frame_occurrence(filled ? solid->owner : Uuid{}, item)}, {command->index}, item_placement(document, item), {}});
      }
      builder.append_paint_event(*command);
    }
  }
  sync({});
  auto publication = std::make_shared<Layer3DScene>(*builder.finish(scene, support));
  scene.layers_3d = publication;
  const Layer3DRevisionHistory history(previous);
  for (auto layer = publication->layers.rbegin(); layer != publication->layers.rend(); ++layer)
    update_layer_3d_revisions(document, scene, *layer, previous, history);
}

void retain_layer_3d_artboard(EvaluatedScene& scene, const Document& document, const Uuid& board) {
  Layer3DSceneRemap remap;
  remap.retained_artboards.push_back(board);
  // Inspect through view(): items are usually shared with retained snapshots, and
  // detaching them copies every draw item even when the board keeps them all.
  const auto& items = scene.items.view();
  remap.items.resize(items.size()); remap.paint_scopes.resize(scene.paint_scopes.size());
  std::vector<std::size_t> offsets(items.size() + 1);
  for (std::size_t i = 0; i < items.size(); ++i) {
    const bool keep = items[i].artboard_owner == board;
    offsets[i + 1] = offsets[i] + keep;
    if (keep) remap.items[i] = offsets[i];
  }
  std::vector<EvaluatedPaintScope> scopes;
  for (std::size_t i = 0; i < scene.paint_scopes.size(); ++i) {
    auto scope = scene.paint_scopes[i];
    const auto* owner = document.owning_artboard(scope.occurrence.owner.empty() ? scope.owner : scope.occurrence.owner);
    if (!owner || owner->id != board) continue;
    remap.paint_scopes[i] = scopes.size();
    scope.begin = offsets.at(scope.begin); scope.end = offsets.at(scope.end);
    scopes.push_back(std::move(scope));
  }
  if (scene.layers_3d) scene.layers_3d = remap_layer_3d_scene(*scene.layers_3d, remap);
  remap_evaluated_occurrences(scene.occurrences, remap);
  scene.paint_scopes = std::move(scopes);
  std::erase_if(scene.artboards, [&](const auto& value) { return value.id != board; });
  if (offsets.back() != items.size())
    std::erase_if(scene.items.edit(), [&](const auto& item) { return item.artboard_owner != board; });
  for (auto& run : scene.spatial_runs) {
    std::erase_if(run.fragments, [&](const auto& fragment) { return !remap.items.at(fragment.item); });
    for (auto& fragment : run.fragments) fragment.item = *remap.items[fragment.item];
    run.begin = offsets.at(run.begin); run.end = offsets.at(run.end);
  }
  std::erase_if(scene.spatial_runs, [](const auto& run) { return run.begin == run.end; });
}
}  // namespace vecto::core
